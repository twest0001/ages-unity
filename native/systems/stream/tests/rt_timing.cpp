// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k cells (plus one proxy each) and 8 moving sources on one thread. The
// limits apply to optimised builds without sanitizers, to medians of repeats,
// with the load allowance of tests/perf_budget.hpp.
#include <stdio.h>

#include <algorithm>
#include <chrono>

#include "tests/perf_budget.hpp"
#include "tests/rt_support.hpp"

#if defined(__SANITIZE_ADDRESS__)
#define RT_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define RT_SANITIZED 1
#endif
#endif
#if defined(__OPTIMIZE__) && !defined(RT_SANITIZED)
constexpr bool kTimed = true;
#else
constexpr bool kTimed = false;
#endif

using namespace rt;

namespace {

double now_ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Times {
    std::vector<double> ms;
    double at(double q)
    {
        std::sort(ms.begin(), ms.end());
        return ms[size_t(double(ms.size() - 1) * q)];
    }
};

// begin + range + end of one frame, without the reports.
double timed_frame(World& w, uint32_t* jobs)
{
    CHECK(w.report(w.reports) == AGES_OK);
    w.reports.clear();
    w.time += 1.0 / 60.0;
    const ages_stream_frame f = {sizeof f, 1, w.time, 1.0f / 60.0f, 0};
    w.commands.resize(w.info.max_commands);
    const ages_view view = view_of(w.commands.data(), w.commands.size());
    w.result.size = sizeof w.result;
    w.result.version = 1;
    const double start = now_ms();
    CHECK(w.lib.api->update_begin(w.lib.ctx, w.handle, &f, cview(w.sources), cview(w.shapes), jobs) == AGES_OK);
    CHECK(w.lib.api->update_range(w.lib.ctx, w.handle, 0, *jobs, 0) == AGES_OK);
    CHECK(w.lib.api->update_end(w.lib.ctx, w.handle, view, &w.result) == AGES_OK);
    const double ms = now_ms() - start;
    w.commands.resize(size_t(w.result.command_count));
    return ms;
}

void run(Host& host, const char* name, float range, float proxy_range, bool enforce)
{
    const ages_perf::LoadProbe probe;
    Lib lib(host);
    const Scene scene = grid_scene(316, 0, range, proxy_range);
    const Bytes blob = scene.cook(lib);

    Times reg;
    for (int i = 0; i < 5; ++i) {
        const double start = now_ms();
        CHECK(lib.add_layout(1, blob) == AGES_OK);
        reg.ms.push_back(now_ms() - start);
        if (i < 4) CHECK(lib.api->layout_unregister(lib.ctx, 1) == AGES_OK);
    }

    // No budgets, so the surroundings are really loaded while the sources move.
    ages_stream_config config;
    CHECK(lib.api->config_default(lib.ctx, &config) == AGES_OK);
    config.max_loads_in_flight = 0;
    config.max_activates_per_frame = 0;
    World w(lib, 1, &config);
    const auto place = [&w](int step) {
        w.sources.clear();
        for (int s = 0; s < 8; ++s)
            w.sources.push_back(source(uint64_t(s + 1), 2000.0f + float(s % 4) * 8000.0f + float(step) * 5.0f,
                                       4000.0f + float(s / 4) * 16000.0f + float(step) * 3.0f));
    };
    uint32_t jobs = 0, most_jobs = 0;
    for (int i = 0; i < 60; ++i) {  // load the surroundings
        place(0);
        timed_frame(w, &jobs);
        w.obey();
    }

    Times moving;
    for (int i = 1; i <= 300; ++i) {
        place(i);
        moving.ms.push_back(timed_frame(w, &jobs));
        CHECK(w.result.flags & AGES_STREAM_RESULT_QUERIED);
        if (jobs > most_jobs) most_jobs = jobs;
        w.obey();
    }

    for (int i = 0; i < 200; ++i) {  // settle, standing still
        timed_frame(w, &jobs);
        w.obey();
    }
    Times skipped;
    for (int i = 0; i < 1000; ++i) {
        skipped.ms.push_back(timed_frame(w, &jobs));
        CHECK(!(w.result.flags & AGES_STREAM_RESULT_QUERIED) && w.commands.empty());
    }

    printf("%s: %zu cells, %zu proxies, %u candidates, %u loaded\n", name, scene.cells.size(), scene.proxies.size(),
           most_jobs, w.result.cells_loaded);
    printf("%s: register %.2f ms (median of 5); moving frame median %.3f, p99 %.3f, max %.3f ms; "
           "skip frame median %.4f, p99 %.4f ms\n",
           name, reg.at(0.5), moving.at(0.5), moving.at(0.99), moving.at(1.0), skipped.at(0.5), skipped.at(0.99));
    if (!kTimed) {
        printf("%s: limits not enforced in this build\n", name);
        return;
    }
    const ages_perf::Load load = probe.finish();
    const struct {
        const char* id;
        double got, limit;
        uint32_t samples;
    } checks[] = {{"moving-frame", moving.at(0.5), 1.0, uint32_t(moving.ms.size())},
                  {"skip-frame", skipped.at(0.5), 0.05, uint32_t(skipped.ms.size())},
                  {"register", reg.at(0.5), 50.0, uint32_t(reg.ms.size())}};
    for (const auto& c : checks) {
        // Only the first configuration is an acceptance line; heavier ones are
        // printed for information.
        if (!enforce) {
            printf("info ws-a.6-%s %s %.4f ms (limit %.2f)\n", c.id, name, c.got, c.limit);
            continue;
        }
        char what[96];
        snprintf(what, sizeof what, "ws-a.6-%s %s", c.id, name);
        const ages_perf::Verdict v = ages_perf::judge_verdict(what, c.got, c.limit, load, c.samples);
        printf("%s ws-a.6-%s %s %.4f ms (limit %.2f)\n",
               v == ages_perf::Verdict::fail ? "AGES-FAIL" : v == ages_perf::Verdict::warn ? "AGES-WARN" : "AGES-PASS",
               c.id, name, c.got, c.limit);
        CHECK(v != ages_perf::Verdict::fail);
    }
}

}  // namespace

int main()
{
    Host host;
    if (kTimed) {
        run(host, "range-1000", 1000, 4000, true);
        run(host, "range-2000", 2000, 8000, false);
    } else {
        run(host, "range-250", 250, 900, false);
    }
    CHECK(host.live == 0);
    return 0;
}
