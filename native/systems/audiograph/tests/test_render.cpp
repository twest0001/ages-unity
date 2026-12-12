// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// render_range through the plugin API: block-accurate sets, sample-accurate triggers,
// delayed variables, finishing, reset, live update, and the same output whatever the
// call sizes.
#include <string.h>

#include "tests/control_graph.hpp"
#include "tests/m1_graphs.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

void script(test::Plugin& p, ages_ag_instance i)
{
    const ages_ag_command commands[] = {
        command(i, AGES_AG_CMD_TRIGGER, kStop, 3000),
        command(i, AGES_AG_CMD_TRIGGER, kGo, 100),
        command(i, AGES_AG_CMD_TRIGGER, kGo, 101),
        command(i, AGES_AG_CMD_SET, kLevel, 300, float_bits(2.5f), AGES_AG_TYPE_FLOAT),
        command(i, AGES_AG_CMD_TRIGGER, kGo, 1000),
        command(i, AGES_AG_CMD_TRIGGER, kGo, 3500),
    };
    CHECK(p.api->instance_post(p.ctx, commands, 6) == AGES_OK);
}

std::vector<Seen> render(test::Plugin& p, ages_ag_instance i, uint32_t call, uint32_t total)
{
    std::vector<Seen> seen;
    std::vector<float> out(call * 2);
    ages_ag_event events[64];
    for (uint32_t at = 0; at < total;) {
        const uint32_t n = total - at < call ? total - at : call;
        const ages_ag_render_item item = p.render(i, out.data(), n, 2, events, 64, AGES_AG_RENDER_VALUES);
        CHECK(item.event_count <= 64);
        for (uint32_t e = 0; e < item.event_count; ++e)
            seen.push_back(Seen{events[e].kind, events[e].index, (uint64_t)at + events[e].frame, events[e].bits});
        for (uint32_t s = 0; s < n * 2; ++s) CHECK(out[s] == 0.0f);
        at += n;
    }
    return seen;
}

void test_events_and_call_sizes()
{
    test::Plugin p;
    const std::vector<uint8_t> blob = control_graph(1.5f);
    CHECK(p.register_graph(1, blob) == AGES_OK);

    ages_ag_graph_info info = {};
    info.size = sizeof info;
    info.version = 1;
    CHECK(p.api->graph_info(p.ctx, 1, &info) == AGES_OK);
    CHECK(info.input_count == 4 && info.output_count == 4 && info.channels == 0);
    CHECK(info.flags & AGES_AG_GRAPH_ONE_SHOT);
    uint32_t index = 99;
    CHECK(p.api->graph_find_vertex(p.ctx, 1, AGES_AG_SIDE_INPUT, ages_name_id("Level"), &index) == AGES_OK &&
          index == kLevel);
    CHECK(p.api->graph_find_vertex(p.ctx, 1, AGES_AG_SIDE_OUTPUT, ages_name_id("Level"), &index) ==
          AGES_ERR_NOT_FOUND);

    const uint32_t kTotal = 4096;
    std::vector<Seen> reference;
    const uint32_t sizes[] = {1, 7, 480, 1000, 4096};
    for (uint32_t size : sizes) {
        const ages_ag_instance i = p.create(1, 64, AGES_AG_INSTANCE_PLAY);
        script(p, i);
        const std::vector<Seen> seen = render(p, i, size, kTotal);
        if (reference.empty()) reference = seen;
        CHECK(seen == reference);
        CHECK(p.api->instance_destroy(p.ctx, i) == AGES_OK);
        CHECK(p.api->instance_destroy(p.ctx, i) == AGES_ERR_INVALID_HANDLE);
    }

    // Block 64: sets apply to the whole block holding their frame, triggers keep it.
    const std::vector<Seen> expected = {
        {AGES_AG_EVENT_TRIGGER, kStarted, 0, 0},
        {AGES_AG_EVENT_VALUE, kValue, 63, float_bits(-1.0f)},
        {AGES_AG_EVENT_TRIGGER, kEcho, 100, 0},
        {AGES_AG_EVENT_TRIGGER, kEcho, 101, 0},
        {AGES_AG_EVENT_VALUE, kValue, 127, float_bits(1.5f)},
        {AGES_AG_EVENT_VALUE, kValue, 383, float_bits(2.5f)},
        {AGES_AG_EVENT_TRIGGER, kEcho, 1000, 0},
        {AGES_AG_EVENT_FINISHED, 0, 3000, 0},
        {AGES_AG_EVENT_TRIGGER, kDone, 3000, 0},
    };
    for (const Seen& s : expected) {
        bool found = false;
        for (const Seen& r : reference) found = found || r == s;
        CHECK(found);
    }
    for (const Seen& r : reference) CHECK(r.frame <= 3071); // nothing after the finish
}

void test_finish_reset_and_errors()
{
    test::Plugin p;
    CHECK(p.register_graph(1, control_graph(1.5f)) == AGES_OK);
    const ages_ag_instance i = p.create(1, 64, 0);
    CHECK(p.api->graph_unregister(p.ctx, 1) == AGES_ERR_STATE);
    CHECK(p.register_graph(1, control_graph(7.0f)) == AGES_ERR_STATE);

    ages_ag_command c = command(i, AGES_AG_CMD_TRIGGER, kStop, 10);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
    float out[256];
    ages_ag_event events[16];
    ages_ag_render_item item = p.render(i, out, 8, 1, events, 16, 0);
    CHECK(item.status == AGES_AG_STATUS_PLAYING && item.frames_written == 8);
    item = p.render(i, out, 100, 1, events, 16, 0);
    CHECK(item.status == AGES_AG_STATUS_FINISHED && item.frames_written == 2);

    c = command(i, AGES_AG_CMD_RESET, 0, 0);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
    item = p.render(i, out, 100, 1, events, 16, 0);
    CHECK(item.status == AGES_AG_STATUS_PLAYING);

    c = command(i, AGES_AG_CMD_SET, kGo, 0, 1, AGES_AG_TYPE_TRIGGER);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_ERR_INVALID_ARG);
    c = command(i, AGES_AG_CMD_SET, kLevel, 0, 1, AGES_AG_TYPE_INT32);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_ERR_INVALID_ARG);
    c = command(i, AGES_AG_CMD_TRIGGER, 9, 0);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_ERR_INVALID_ARG);

    // The queue is bounded.
    c = command(i, AGES_AG_CMD_TRIGGER, kGo, 1u << 20);
    for (uint32_t k = 0; k < AGES_AG_DEFAULT_COMMANDS; ++k) CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_ERR_BUFFER_TOO_SMALL);

    const ages_ag_instance gone = {i.id + (1ull << 32)};
    item = p.render(gone, out, 4, 1, events, 16, 0);
    CHECK(item.status == AGES_ERR_INVALID_HANDLE);
    CHECK(p.api->instance_destroy(p.ctx, i) == AGES_OK);
    CHECK(p.api->graph_unregister(p.ctx, 1) == AGES_OK);
}

void test_live_update()
{
    test::Plugin p;
    CHECK(p.register_graph(1, control_graph(1.5f)) == AGES_OK);
    const ages_ag_instance i = p.create(1, 64, AGES_AG_INSTANCE_PLAY);
    ages_ag_command c = command(i, AGES_AG_CMD_SET, kLevel, 0, float_bits(4.0f), AGES_AG_TYPE_FLOAT);
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
    float out[256];
    ages_ag_event events[16];
    p.render(i, out, 160, 1, events, 16, AGES_AG_RENDER_VALUES);

    c = command(i, AGES_AG_CMD_TRIGGER, kGo, 200); // queued across the swap
    CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
    CHECK(p.register_graph(1, control_graph(9.0f), AGES_AG_REGISTER_LIVE_UPDATE) == AGES_OK);
    uint64_t freed = 1;
    CHECK(p.api->collect(p.ctx, &freed) == AGES_OK && freed == 0);
    const ages_ag_render_item item = p.render(i, out, 128, 1, events, 16, AGES_AG_RENDER_VALUES);
    CHECK(item.status == AGES_AG_STATUS_PLAYING);
    // The set value and the delayed variable survived; the queued trigger kept its frame.
    bool echo = false;
    for (uint32_t e = 0; e < item.event_count; ++e) {
        if (events[e].kind == AGES_AG_EVENT_TRIGGER && events[e].index == kEcho) echo = events[e].frame == 40;
        if (events[e].kind == AGES_AG_EVENT_VALUE) CHECK(events[e].bits == float_bits(4.0f));
        CHECK(events[e].kind != AGES_AG_EVENT_NODE_RESET);
        CHECK(!(events[e].kind == AGES_AG_EVENT_TRIGGER && events[e].index == kStarted));
    }
    CHECK(echo);
    CHECK(p.api->collect(p.ctx, &freed) == AGES_OK && freed > 0);
}

// Perlin noise runs on time while X is unbound and follows X once it is wired.
std::vector<uint8_t> perlin_graph(bool wired)
{
    test::BlobBuilder b;
    const uint32_t x = b.add_input("X", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, b.lit_float(0.25f));
    const uint32_t noise = b.add_node("ages.noise.perlin.float", "noise");
    b.set_uid(noise, 1);
    b.set_float(noise, "Seed", 0.5f);
    if (wired) b.bind_input(noise, "X", x);
    b.output_from_node(b.add_output("Value", AGES_AG_TYPE_FLOAT, AGES_AG_ROLE_NONE, AGES_AG_VERTEX_WATCH), noise,
                       "Normalized");
    return b.finish();
}

// A live update that rewires a node which keeps its state takes effect.
void test_live_rewire()
{
    uint64_t value = 0;
    const auto render = [&value](test::Plugin& p, ages_ag_instance i) {
        float out[512];
        ages_ag_event events[64];
        const ages_ag_render_item item = p.render(i, out, 512, 1, events, 64, AGES_AG_RENDER_VALUES);
        CHECK(item.status >= 0 && item.event_count <= 64);
        for (uint32_t e = 0; e < item.event_count; ++e) {
            CHECK(events[e].kind != AGES_AG_EVENT_NODE_RESET);
            if (events[e].kind == AGES_AG_EVENT_VALUE) value = events[e].bits;
        }
        return value;
    };
    test::Plugin fresh;
    CHECK(fresh.register_graph(1, perlin_graph(true)) == AGES_OK);
    const uint64_t wired = render(fresh, fresh.create(1, 64, 0));

    test::Plugin p;
    CHECK(p.register_graph(1, perlin_graph(false)) == AGES_OK);
    const ages_ag_instance i = p.create(1, 64, 0);
    CHECK(render(p, i) != wired);
    CHECK(p.register_graph(1, perlin_graph(true), AGES_AG_REGISTER_LIVE_UPDATE) == AGES_OK);
    CHECK(render(p, i) == wired);
}

// The M1 graphs render the same samples whatever the call sizes.
void test_m1_call_sizes()
{
    for (uint32_t which = 0; which < 3; ++which) {
        const std::vector<float> reference = render_m1(which);
        for (uint32_t size : {7u, 480u, 1000u, 4096u}) CHECK(render_m1(which, size) == reference);
        const std::vector<float> head(reference.begin(), reference.begin() + 48000 * 2);
        CHECK(render_m1(which, 1, 48000) == head);
    }
}

} // namespace

int main()
{
    test_m1_call_sizes();
    test_events_and_call_sizes();
    test_finish_reset_and_errors();
    test_live_update();
    test_live_rewire();
    return 0;
}
