// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The shared plumbing: plugin entry, catalogue, buffers, the op harness and the blob
// builder, driven with a small op of our own.
#include <string.h>

#include "src/context.hpp"
#include "tests/blob_builder.hpp"
#include "tests/op_harness.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

using namespace ages::ag;

namespace {

// Test op: output = input * gain; counts blocks; fires "Done" at frame 7 of the
// block in which "Go" fires; holds the buffer given by "Wave".
struct ProbeState {
    uint32_t blocks;
    uint64_t held;
    Rel<float> history;
};

uint64_t probe_size(const OpCreate& c)
{
    Carver carver{nullptr, sizeof(ProbeState), 0};
    carver.take<float>((uint32_t)c.settings->block_frames);
    return carver.used;
}
ages_result probe_init(const OpCreate& c, const OpContext& ctx)
{
    ProbeState* s = static_cast<ProbeState*>(ctx.state);
    Carver carver{static_cast<uint8_t*>(ctx.state), sizeof(ProbeState), probe_size(c)};
    s->history = carver.take<float>((uint32_t)c.settings->block_frames);
    return AGES_OK;
}
void probe_execute(const OpContext& ctx)
{
    ProbeState* s = static_cast<ProbeState*>(ctx.state);
    Trigger* done = static_cast<Trigger*>(ctx.outputs[1]);
    done->advance_block();
    const float* in = static_cast<const float*>(ctx.inputs[0]);
    const float gain = *static_cast<const float*>(ctx.inputs[1]);
    float* out = static_cast<float*>(ctx.outputs[0]);
    float* history = s->history.get(ctx.state);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) {
        out[i] = in[i] * gain + history[i];
        history[i] = in[i];
    }
    if (static_cast<const Trigger*>(ctx.inputs[2])->is_triggered_in_block()) done->trigger_frame(7);
    const uint64_t wave = static_cast<const BufferSlot*>(ctx.inputs[3])->id;
    if (wave != s->held) {
        buffer_release(ctx.runtime, s->held);
        PcmView view;
        s->held = buffer_acquire(ctx.runtime, wave, &view) ? wave : 0;
    }
    ++s->blocks;
    *static_cast<int32_t*>(ctx.outputs[2]) = (int32_t)s->blocks;
}

const OpVertex kIn[] = {
    {"Audio", "Audio", "", AGES_AG_TYPE_AUDIO, 0, 0, 0, 0},
    {"Gain", "Gain", "", AGES_AG_TYPE_FLOAT, 0, 0, 0, 0x3F800000},
    {"Go", "Go", "", AGES_AG_TYPE_TRIGGER, 0, 0, 0, 0},
    {"Wave", "Wave", "", AGES_AG_TYPE_BUFFER, 0, 0, 0, 0},
};
const OpVertex kOut[] = {
    {"Out", "Out", "", AGES_AG_TYPE_AUDIO, 0, 0, 0, 0},
    {"Done", "Done", "", AGES_AG_TYPE_TRIGGER, 0, 0, 0, 0},
    {"Blocks", "Blocks", "", AGES_AG_TYPE_INT32, 0, 0, 0, 0},
};
const OpDesc kProbe = {"ages.test.probe", "ages.test.probe", "", "Probe", "Test", "test op", 1, 0, 1, 16,
                       kIn, 4, 3, kOut, probe_size, probe_init, probe_execute, nullptr, nullptr, nullptr};

void test_harness()
{
    test::OpHarness h(kProbe, 48000, 64);
    CHECK(h.register_buffer(5, std::vector<float>(100, 0.5f), 1, 48000));
    h.set_float("Gain", 2.0f);
    CHECK(h.create());
    for (int i = 0; i < 64; ++i) h.audio_in("Audio")[i] = (float)i;
    h.run();
    CHECK(h.audio_out("Out")[3] == 6.0f);
    CHECK(h.fired("Done").empty());
    CHECK(h.int_out("Blocks") == 1);

    h.set_buffer("Wave", 5);
    h.trigger("Go", 70); // second block from now
    h.run();
    CHECK(h.buffers().use_count(5) == 1);
    CHECK(h.fired("Done").empty());
    const std::vector<uint8_t> saved = h.save_state();
    const std::vector<float> first = h.run_audio("Out", 1);
    CHECK(h.fired("Done").size() == 1 && h.fired("Done")[0] == 7);
    h.load_state(saved); // another address, same bytes
    const std::vector<float> again = h.run_audio("Out", 1);
    CHECK(first == again && h.int_out("Blocks") == 3);
    h.set_buffer("Wave", 0);
    h.run();
    CHECK(h.buffers().use_count(5) == 0);
}

void test_buffers()
{
    TestHost host;
    BufferRegistry r;
    CHECK(r.init(ages::Host(&host.api)));
    float frames[4] = {1, 2, 3, 4};
    ages_ag_buffer_desc d = {};
    d.size = sizeof d;
    d.version = 1;
    d.frames = frames;
    d.frame_count = 2;
    d.channels = 2;
    d.sample_rate = 48000;
    d.format = AGES_AG_PCM_F32;
    for (uint64_t round = 0; round < 3; ++round) {
        for (uint64_t id = 1; id <= 2000; ++id) CHECK(r.register_buffer(round * 100000 + id, &d) == AGES_OK);
        for (uint64_t id = 1; id <= 2000; ++id) {
            PcmView v;
            CHECK(r.acquire(round * 100000 + id, &v) && v.frame_count == 2);
            CHECK(r.unregister_buffer(round * 100000 + id) == AGES_ERR_STATE);
            CHECK(r.register_buffer(round * 100000 + id, &d) == AGES_ERR_STATE);
            r.release(round * 100000 + id);
            CHECK(r.unregister_buffer(round * 100000 + id) == AGES_OK);
            CHECK(!r.acquire(round * 100000 + id, &v));
        }
    }
    r.shutdown();
    CHECK(host.live == 0);
}

void test_plugin_and_blob()
{
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc && !strcmp(desc->name, "audiograph"));
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    const ages_ag_api* api = static_cast<const ages_ag_api*>(desc->api);
    CHECK(api->size == sizeof *api);
    uint32_t count = 0;
    CHECK(api->op_count(ctx, &count) == AGES_OK && count == catalog_count());
    for (uint32_t i = 0; i < count; ++i) {
        ages_ag_op_info info = {};
        info.size = sizeof info;
        info.version = 1;
        CHECK(api->op_info(ctx, i, &info) == AGES_OK);
        CHECK(ctx->catalog.find(info.kind_id) == catalog_at(i));
    }
    desc->shutdown(ctx);
    CHECK(host.live == 0);

    test::BlobBuilder b;
    const uint32_t node = b.add_node_desc(kProbe);
    b.set_float(node, "Gain", 0.5f);
    const uint32_t out = b.add_output("Out Mono", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0);
    b.output_from_node(out, node, "Out");
    b.layout(AGES_AG_LAYOUT_MONO);
    const std::vector<uint8_t> blob = b.finish();
    ages_ag_graph_header h;
    memcpy(&h, blob.data(), sizeof h);
    CHECK(h.total_size == blob.size() && h.channels == 1 && h.binding_count == 4 && h.string_bytes > 1);
}

// The catalogue check rejects broken tables.
void test_self_check()
{
    TestHost host;
    const OpDesc* ops[2] = {&kProbe, &kProbe};
    const OpTable twice = {ops, 2, 0, nullptr, 0, 0};
    const OpTable once = {ops, 1, 0, nullptr, 0, 0};
    const OpTable* a[1] = {&twice};
    const OpTable* b[1] = {&once};
    CHECK(!catalog_self_check_tables(ages::Host(&host.api), a, 1));
    CHECK(catalog_self_check_tables(ages::Host(&host.api), b, 1));
}

} // namespace

int main()
{
    test_harness();
    test_buffers();
    test_plugin_and_blob();
    test_self_check();
    return 0;
}
