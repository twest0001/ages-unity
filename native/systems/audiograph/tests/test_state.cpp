// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// state_save / state_load: byte-identical round trips, output that continues as if
// never saved, and loading into a changed graph.
#include <string.h>

#include "tests/control_graph.hpp"
#include "tests/m1_graphs.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>* v = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
    return AGES_OK;
}

std::vector<uint8_t> save(test::Plugin& p)
{
    std::vector<uint8_t> blob;
    const ages_writer w = {&blob, append};
    CHECK(p.desc->state_save(p.ctx, &w) == AGES_OK);
    return blob;
}

// The events of the next `frames` frames of every instance, flattened.
std::vector<uint64_t> run(test::Plugin& p, const std::vector<ages_ag_instance>& instances, uint32_t frames)
{
    std::vector<uint64_t> seen;
    std::vector<float> out(480);
    ages_ag_event events[64];
    for (uint32_t at = 0; at < frames; at += 480) {
        for (const ages_ag_instance i : instances) {
            const ages_ag_render_item item = p.render(i, out.data(), 480, 1, events, 64, AGES_AG_RENDER_VALUES);
            CHECK(item.status >= 0 && item.event_count <= 64);
            seen.push_back((uint64_t)item.status << 32 | item.frames_written);
            for (uint32_t e = 0; e < item.event_count; ++e) {
                seen.push_back((uint64_t)events[e].kind << 32 | events[e].index);
                seen.push_back((uint64_t)(at + events[e].frame));
                seen.push_back(events[e].bits);
            }
        }
    }
    return seen;
}

// Three instances part way through: one with queued commands, one with a command
// still in its ring, one destroyed so the handle pool has a hole.
std::vector<ages_ag_instance> set_up(test::Plugin& p)
{
    CHECK(p.register_graph(7, control_graph(1.5f)) == AGES_OK);
    std::vector<ages_ag_instance> all;
    for (int k = 0; k < 4; ++k) all.push_back(p.create(7, k == 3 ? 256 : 64, AGES_AG_INSTANCE_PLAY));
    CHECK(p.api->instance_destroy(p.ctx, all[1]) == AGES_OK);
    all.erase(all.begin() + 1);
    const ages_ag_command commands[] = {
        command(all[0], AGES_AG_CMD_SET, kLevel, 10, float_bits(3.0f), AGES_AG_TYPE_FLOAT),
        command(all[0], AGES_AG_CMD_TRIGGER, kGo, 700),
        command(all[1], AGES_AG_CMD_TRIGGER, kStop, 130),
        command(all[2], AGES_AG_CMD_TRIGGER, kGo, 90),
        command(all[2], AGES_AG_CMD_TRIGGER, kStop, 5000),
    };
    CHECK(p.api->instance_post(p.ctx, commands, 5) == AGES_OK);
    run(p, all, 480);
    const ages_ag_command late = command(all[0], AGES_AG_CMD_TRIGGER, kGo, 900);
    CHECK(p.api->instance_post(p.ctx, &late, 1) == AGES_OK);
    return all;
}

void test_round_trip()
{
    std::vector<uint8_t> blob;
    std::vector<uint64_t> expected;
    std::vector<ages_ag_instance> handles;
    uint64_t next_handle = 0;
    {
        test::Plugin p;
        handles = set_up(p);
        blob = save(p);
        CHECK(save(p) == blob);
        int64_t bytes = 0;
        CHECK(p.desc->query(p.ctx, "state_bytes_estimate", &bytes) == AGES_OK && bytes > 0);
        CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_ERR_STATE);
        expected = run(p, handles, 9600);
        next_handle = p.create(7, 64, 0).id;
    }
    test::Plugin q;
    CHECK(q.register_graph(7, control_graph(1.5f)) == AGES_OK);
    CHECK(q.desc->state_load(q.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(save(q) == blob);
    CHECK(run(q, handles, 9600) == expected);
    CHECK(q.create(7, 64, 0).id == next_handle);
}

void test_changed_graph()
{
    std::vector<uint8_t> blob;
    std::vector<ages_ag_instance> handles;
    {
        test::Plugin p;
        handles = set_up(p);
        blob = save(p);
    }
    test::Plugin q;
    CHECK(q.register_graph(7, control_graph(8.0f)) == AGES_OK);
    CHECK(q.desc->state_load(q.ctx, blob.data(), blob.size()) == AGES_OK);
    float out[480];
    ages_ag_event events[64];
    const ages_ag_render_item item = q.render(handles[0], out, 480, 1, events, 64, AGES_AG_RENDER_VALUES);
    bool echo = false;
    for (uint32_t e = 0; e < item.event_count; ++e) {
        CHECK(events[e].kind != AGES_AG_EVENT_NODE_RESET);
        CHECK(!(events[e].kind == AGES_AG_EVENT_TRIGGER && events[e].index == kStarted));
        if (events[e].kind == AGES_AG_EVENT_TRIGGER && events[e].index == kEcho) echo = true;
        if (events[e].kind == AGES_AG_EVENT_VALUE) CHECK(events[e].bits == float_bits(3.0f));
    }
    CHECK(echo); // the queued triggers survived
}

// A reverb's state is saved without its scratch and unreachable history; the
// restored instance saves the same bytes and sounds the same.
void test_reverb_round_trip()
{
    const auto render = [](test::Plugin& p, ages_ag_instance i, uint32_t frames) {
        std::vector<float> out((size_t)frames * 2);
        CHECK(p.render(i, out.data(), frames, 2).status >= 0);
        return out;
    };
    std::vector<uint8_t> blob;
    std::vector<float> expected;
    ages_ag_instance instance;
    {
        test::Plugin p;
        CHECK(p.register_graph(1, synth_pad_graph()) == AGES_OK);
        instance = p.create(1, kM1BlockFrames, AGES_AG_INSTANCE_PLAY, kM1SampleRate);
        render(p, instance, 100000); // longer than any line of the reverb
        blob = save(p);
        CHECK(blob.size() < 300000); // the whole state is about 600 KB
        expected = render(p, instance, 48000);
    }
    test::Plugin q;
    CHECK(q.register_graph(1, synth_pad_graph()) == AGES_OK);
    CHECK(q.desc->state_load(q.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(save(q) == blob);
    CHECK(render(q, instance, 48000) == expected);
}

void test_bad_blobs()
{
    std::vector<uint8_t> blob;
    {
        test::Plugin p;
        set_up(p);
        blob = save(p);
    }
    test::Plugin q;
    // No graph registered: the instances are dropped, the load succeeds.
    CHECK(q.desc->state_load(q.ctx, blob.data(), blob.size()) == AGES_OK);
    int64_t bytes = 1;
    CHECK(q.desc->query(q.ctx, "state_bytes_estimate", &bytes) == AGES_OK && bytes == 0);
    CHECK(q.register_graph(7, control_graph(1.5f)) == AGES_OK);
    for (size_t cut = 0; cut < blob.size(); cut += 97)
        CHECK(q.desc->state_load(q.ctx, blob.data(), cut) == AGES_ERR_CORRUPT_DATA);
    // A flipped byte fails the checksum.
    for (size_t at = 48; at < blob.size(); at += 131) {
        std::vector<uint8_t> bad = blob;
        bad[at] ^= 0x5A;
        CHECK(q.desc->state_load(q.ctx, bad.data(), bad.size()) < 0);
    }
    CHECK(q.desc->state_load(q.ctx, blob.data(), blob.size()) == AGES_OK);
}

} // namespace

int main()
{
    test_round_trip();
    test_changed_graph();
    test_reverb_round_trip();
    test_bad_blobs();
    return 0;
}
