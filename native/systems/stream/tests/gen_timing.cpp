// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 200k objects and 100k references on one thread: time and peak temporary memory.
// The 2 s limit applies to optimised builds without sanitizers, with the load
// allowance of tests/perf_budget.hpp (one run: it takes about a second).
#include <chrono>

#include "tests/gen_support.hpp"
#include "tests/perf_budget.hpp"

#if defined(__SANITIZE_ADDRESS__)
#define GEN_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GEN_SANITIZED 1
#endif
#endif
#if defined(__OPTIMIZE__) && !defined(GEN_SANITIZED)
constexpr bool kTimed = true;
#else
constexpr bool kTimed = false;
#endif

int main()
{
    using namespace gentest;
    const uint32_t groups = kTimed ? 50000 : 2500;  // four objects and two references each

    ages::Rng rng(2026);
    Input in;
    in.grids = {grid("main", AGES_STREAM_GRID_LOOSE, 128.0f), grid("detail", AGES_STREAM_GRID_SQUARE, 64.0f),
                grid("proxy1", AGES_STREAM_GRID_LOOSE, 512.0f, AGES_STREAM_GRID_PROXY),
                grid("proxy2", AGES_STREAM_GRID_LOOSE, 2048.0f, AGES_STREAM_GRID_PROXY)};
    for (const char* name : {"night", "event", "quest", "interior"})
        in.layers.push_back({ages_name_id(name), AGES_STREAM_NONE, AGES_STREAM_ACTIVATED, 0});
    in.layer_indices = {0, 1, 2, 3};
    in.proxy_layers = {{ages_name_id("near"), 2, 1, AGES_STREAM_PROXY_LAYER_SPATIAL},
                       {ages_name_id("far"), 3, AGES_STREAM_NONE, AGES_STREAM_PROXY_LAYER_SPATIAL}};
    in.objects.reserve(groups * 4);
    for (uint32_t g = 0; g < groups; ++g) {
        const float x = uniform(rng, -4000, 4000), z = uniform(rng, -4000, 4000);
        const uint32_t grid_index = rng.next_below(5) ? 0 : 1;
        const bool layered = rng.next_below(10) == 0;
        const uint32_t layer = rng.next_below(4);
        for (uint32_t k = 0; k < 4; ++k) {
            const float ox = x + uniform(rng, 0, 20), oz = z + uniform(rng, 0, 20);
            ages_stream_gen_object o =
                object(box(ox, 0, oz, ox + uniform(rng, 1, 15), uniform(rng, 1, 30), oz + uniform(rng, 1, 15)),
                       grid_index, AGES_STREAM_OBJ_SPATIAL, 0);
            o.layer_first = layer;
            o.layer_count = layered ? 1 : 0;
            in.objects.push_back(o);
        }
        in.refs.push_back({g * 4, g * 4 + 1});
        in.refs.push_back({g * 4 + 2, g * 4 + 1});
    }

    Host host;  // one worker
    const ages_perf::LoadProbe probe;
    const auto start = std::chrono::steady_clock::now();
    const Result r = run(host, in);  // both calls: sizes, then data
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    EXPECT(r.code == AGES_OK && host.live == 0);
    if (kTimed) EXPECT(ages_perf::judge("gen.timing", seconds, 2.0, probe.finish(), 1, "s"));

    char detail[256];
    snprintf(detail, sizeof detail,
             "%zu objects, %zu refs -> %zu cells, %zu proxies; %.3f s for both calls%s, peak temp %.1f MiB",
             in.objects.size(), in.refs.size(), r.cells.size(), r.proxies.size(), seconds,
             kTimed ? "" : " (unoptimised or sanitized: not judged)", double(host.peak) / (1024.0 * 1024.0));
    report("gen.timing", detail);
    return finish();
}
