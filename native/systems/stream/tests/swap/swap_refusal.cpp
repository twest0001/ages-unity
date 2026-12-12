// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot swap of the stream library, through the loader, to images whose state format
// is incompatible (tests/swap/variant.cpp). Each swap must be refused with
// AGES_ERR_VERSION and a logged reason, the old image must keep running exactly as
// if nothing happened, and a compatible swap afterwards must still work.
// Usage: ages_stream_swap_refusal <library dir> <staging dir>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "ages/ages_loader.h"
#include "tests/rt_support.hpp"

using namespace rt;

#if defined(_WIN32)
#define LIB(n) "/ages_stream" n ".dll"
#else
#define LIB(n) "/libages_stream" n ".so"
#endif

namespace {

const char* g_dir;

struct Path {
    char p[1024];
    explicit Path(const char* file) { snprintf(p, sizeof p, "%s%s", g_dir, file); }
};

constexpr uint64_t kAsset = 7;
constexpr int kFrames = 120;      // per run
constexpr int kSwapFrame = 60;    // swaps are tried after this frame

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b;
    CHECK(ages_loader_get(p, &b) == AGES_OK && b.size == sizeof b && b.ctx && b.api && b.desc);
    return b;
}

// The plugin through the loader's current binding (no init or shutdown of its own).
struct Bound {
    Host& host;
    ages_loader_binding b;
    Lib lib;
    Bound(Host& h, ages_loader_plugin* p) : host(h), b(binding(p)), lib(h, b.desc, b.ctx) {}
};

// One frame's outcome, enough to tell two runs apart.
struct Frame {
    std::vector<ages_stream_command> commands;
    ages_stream_frame_result result;
};

bool same(const Frame& a, const Frame& b)
{
    return a.commands.size() == b.commands.size() &&
           (a.commands.empty() ||
            memcmp(a.commands.data(), b.commands.data(), a.commands.size() * sizeof(ages_stream_command)) == 0) &&
           a.result.flags == b.result.flags && a.result.cells_wanted == b.result.cells_wanted &&
           a.result.proxies_visible == b.result.proxies_visible && a.result.loads_in_flight == b.result.loads_in_flight;
}

void step(World& w, int frame)
{
    const float a = float(frame) * 0.02f;
    w.sources = {source(1, 1600 + 1100 * cosf(a), 1600 + 1100 * sinf(a))};
    w.frame();
    w.obey();
}

Bytes state_of(const Lib& lib) { return lib.save(); }

// Every log line since the last call, joined.
std::vector<ages_log_record> drain()
{
    std::vector<ages_log_record> out(256);
    out.resize(ages_loader_drain_log(out.data(), uint32_t(out.size())));
    return out;
}
bool logged(const std::vector<ages_log_record>& log, int32_t level, const char* text)
{
    for (const ages_log_record& r : log)
        if (r.level == level && strstr(r.message, text)) return true;
    return false;
}

// Begin, re-register the layout in the new context (as a host does), commit.
ages_swap_report swap(ages_loader_plugin* p, const char* path, const Bytes& layout)
{
    ages_loader_pending* pending = nullptr;
    ages_loader_binding next;
    ages_swap_report report;
    if (ages_loader_swap_begin(p, path, &pending, &next, &report) < 0) {
        CHECK(!pending);
        return report;
    }
    const ages_stream_api* api = static_cast<const ages_stream_api*>(next.api);
    CHECK(api->layout_register(next.ctx, kAsset, layout.data(), layout.size()) == AGES_OK);
    ages_loader_swap_commit(pending, &report);
    return report;
}

// A refused swap: stage, result and log line as expected, and the old image,
// its context, its generation and its state are exactly as before.
void expect_refused(Host& host, ages_loader_plugin* p, const char* file, const Bytes& layout, int32_t stage,
                    const char* why)
{
    const ages_loader_binding was = binding(p);
    const Bytes before = state_of(Bound(host, p).lib);
    drain();
    const ages_swap_report r = swap(p, Path(file).p, layout);
    const std::vector<ages_log_record> log = drain();
    if (r.stage != stage || r.result != AGES_ERR_VERSION)
        fprintf(stderr, "%s: stage %d result %d (expected %d %d)\n", file, r.stage, r.result, stage,
                AGES_ERR_VERSION);
    CHECK(r.stage == stage && r.result == AGES_ERR_VERSION);
    CHECK(r.old_schema == AGES_STREAM_STATE_SCHEMA && r.new_schema == 2);
    CHECK(logged(log, AGES_LOG_ERROR, why));
    const ages_loader_binding now = binding(p);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.desc == was.desc && now.generation == was.generation);
    CHECK(now.desc->state_schema == AGES_STREAM_STATE_SCHEMA);
    CHECK(state_of(Bound(host, p).lib) == before);
    printf("  refused as expected: %-34s stage %d result %d (\"%s\")\n", file + 1, r.stage, r.result, why);
}

// kFrames frames of one moving source; with `swaps`, the refused swaps (and one
// compatible swap) happen after kSwapFrame. Returns every frame's outcome.
std::vector<Frame> run(Host& host, ages_loader_plugin* p, const Bytes& layout, bool swaps)
{
    std::vector<Frame> frames;
    ages_stream_world handle;
    double time = 0;
    {
        Bound bound(host, p);
        CHECK(bound.lib.add_layout(kAsset, layout) == AGES_OK);
        World w(bound.lib, kAsset);
        handle = w.handle;
        for (int f = 0; f < kSwapFrame; ++f) {
            step(w, f);
            frames.push_back({w.commands, w.result});
        }
        time = w.time;
    }
    uint32_t generation = binding(p).generation;
    std::vector<ages_stream_cell_report> carried;  // reports the engine still owes
    if (swaps) {
        expect_refused(host, p, LIB("_schema2"), layout, AGES_SWAP_STAGE_PREFLIGHT,
                       "cannot load the current state schema");
        expect_refused(host, p, LIB("_strictload"), layout, AGES_SWAP_STAGE_LOAD_STATE, "swap rolled back");
        // A compatible image still swaps in, keeping the world and its handle.
        const ages_swap_report ok = swap(p, Path(LIB("")).p, layout);
        CHECK(ok.result == AGES_OK && ok.stage == AGES_SWAP_STAGE_DONE && ok.state_bytes > 0);
        CHECK(binding(p).generation == ++generation);
    }
    {
        Bound bound(host, p);
        World w(bound.lib, handle);
        // Reports for the last frame before the swaps were queued in the old World object.
        const Frame& last = frames.back();
        for (const ages_stream_command& c : last.commands) {
            if (c.op == AGES_STREAM_OP_LOAD || c.op == AGES_STREAM_OP_DEACTIVATE)
                carried.push_back({c.index, AGES_STREAM_LOADED});
            else if (c.op == AGES_STREAM_OP_ACTIVATE) carried.push_back({c.index, AGES_STREAM_ACTIVATED});
            else if (c.op == AGES_STREAM_OP_UNLOAD) carried.push_back({c.index, AGES_STREAM_UNLOADED});
        }
        w.reports = carried;
        w.time = time;
        for (int f = kSwapFrame; f < kFrames; ++f) {
            step(w, f);
            frames.push_back({w.commands, w.result});
        }
        CHECK(bound.lib.api->world_destroy(bound.lib.ctx, handle) == AGES_OK);
        CHECK(bound.lib.api->layout_unregister(bound.lib.ctx, kAsset) == AGES_OK);
    }
    return frames;
}

}  // namespace

int main(int argc, char** argv)
{
    CHECK(argc == 3);
    g_dir = argv[1];
    Host host;
    host.space.handedness = AGES_HANDED_RIGHT;  // x right, y forward, z up; the loader checks it
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = argv[2];
    config.host = &host.api;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);

    // The variants really are incompatible, and opening them on their own works.
    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open("stream", Path(LIB("_schema2")).p, &p) == AGES_OK);
    CHECK(binding(p).desc->state_schema == 2 && binding(p).desc->state_schema_min == 2);
    CHECK(ages_loader_close(p) == AGES_OK);

    CHECK(ages_loader_open("stream", Path(LIB("")).p, &p) == AGES_OK);
    CHECK(binding(p).desc->state_schema == AGES_STREAM_STATE_SCHEMA);
    Bytes layout;
    {
        Bound bound(host, p);
        layout = grid_scene(24).cook(bound.lib);
    }

    const std::vector<Frame> plain = run(host, p, layout, false);
    const std::vector<Frame> swapped = run(host, p, layout, true);
    CHECK(plain.size() == size_t(kFrames) && swapped.size() == plain.size());
    size_t commands = 0;
    for (size_t i = 0; i < plain.size(); ++i) {
        if (!same(plain[i], swapped[i])) fprintf(stderr, "frame %zu differs\n", i);
        CHECK(same(plain[i], swapped[i]));
        commands += plain[i].commands.size();
    }
    CHECK(commands > 50);
    CHECK(ages_loader_close(p) == AGES_OK);
    printf("AGES-PASS stream swap refusal: schema 2 refused at preflight, a reader that cannot read the state "
           "refused at load-state, old image kept; %zu commands identical to the run without swaps\n",
           commands);
    return 0;
}
