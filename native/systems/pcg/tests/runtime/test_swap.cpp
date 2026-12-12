// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.swap: swapping the library in the middle of a generation gives the same
// batches as not swapping. Before the good swap, swaps to two images whose state
// format is incompatible must be refused, leaving the old image running.
#include <string.h>

#include "harness.hpp"

#include "ages/ages_loader.h"

using namespace pcgtest;

namespace {

std::vector<uint8_t> graph_blob()
{
    Graph g;
    const uint32_t src = g.sources();
    const uint32_t a = g.emit(40, 8, 3);
    const uint32_t rays = g.rays();
    const uint32_t hit = g.spawn(10);
    const uint32_t b = g.emit(25, 4, 4);
    const uint32_t copy = g.copy();
    const uint32_t plain = g.spawn(20);
    g.edge(src, "Out", a, "In");
    g.edge(a, "Out", rays, "In");
    g.edge(rays, "Out", hit, "In");
    g.edge(src, "Out", b, "In");
    g.edge(b, "Out", copy, "In");
    g.edge(copy, "Out", plain, "In");
    return g.build();
}

void ground(const ages_pcg_query& q, ages_pcg_query_result& r)
{
    r.hit = 1;
    r.position = ages_pcg_dvec3{q.origin.x, q.origin.y, -1.0};
}

void set_sources(Pcg& pcg, ages_pcg_world w)
{
    pcg.volume(w, 5, 1, {8, -8, 0}, {6, 6, 6});
    pcg.volume(w, 6, 1, {32, -32, 0}, {20, 20, 6});
}

// Run to the end, answering queries.
void finish(Pcg& pcg, ages_pcg_world w)
{
    for (int round = 0;; ++round) {
        CHECK(round < 100);
        const Run r = pcg.run(w);
        if (r.status != AGES_PCG_STATUS_WAITING_HOST) return;
        pcg.answer(w, ground);
    }
}

Host* g_host;

// An error line containing `text` was logged since the last clear.
bool logged(const char* text)
{
    while (g_host->error_lock.test_and_set(std::memory_order_acquire)) {
    }
    const bool found = strstr(g_host->error_text, text) != nullptr;
    g_host->error_text[0] = 0;
    g_host->error_lock.clear(std::memory_order_release);
    return found;
}

// A swap to `path` must fail at `stage` with AGES_ERR_VERSION and an error line
// containing `why`; the old image, context, generation and progress stay as they were.
void expect_refused(ages_loader_plugin* plugin, Pcg& pcg, ages_pcg_generator g, const char* path, int32_t stage,
                    const char* why)
{
    ages_loader_binding was = {};
    was.size = sizeof was;
    CHECK(ages_loader_get(plugin, &was) == AGES_OK);
    const ages_pcg_generator_info before = pcg.info(g);
    logged("");  // forget older lines

    ages_loader_pending* pending = nullptr;
    ages_loader_binding next = {};
    next.size = sizeof next;
    ages_swap_report report = {};
    report.size = sizeof report;
    report.version = AGES_SWAP_REPORT_VERSION;
    if (ages_loader_swap_begin(plugin, path, &pending, &next, &report) >= 0) {
        // As a host does: re-register the asset in the new context, then commit.
        pcg.use(next.desc, next.ctx);
        pcg.asset(1, graph_blob());
        CHECK(ages_loader_swap_commit(pending, &report) < 0);
    } else {
        CHECK(pending == nullptr);
    }
    if (report.stage != stage || report.result != AGES_ERR_VERSION)
        fprintf(stderr, "%s: stage %d result %d (expected %d %d)\n", path, report.stage, report.result, stage,
                AGES_ERR_VERSION);
    CHECK(report.stage == stage && report.result == AGES_ERR_VERSION);
    CHECK(report.old_schema == AGES_PCG_STATE_SCHEMA && report.new_schema == 2);
    CHECK(logged(why));

    ages_loader_binding now = {};
    now.size = sizeof now;
    CHECK(ages_loader_get(plugin, &now) == AGES_OK);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.desc == was.desc && now.generation == was.generation);
    pcg.use(now.desc, now.ctx);
    const ages_pcg_generator_info after = pcg.info(g);
    CHECK(after.cells_generated == before.cells_generated && after.cells_queued == before.cells_queued &&
          after.batch_count == before.batch_count);
    printf("  refused as expected: stage %d result %d (\"%s\")\n", report.stage, report.result, why);
}

std::map<uint64_t, uint64_t> generate(const char* from, const char* to)
{
    ages_loader_plugin* plugin = nullptr;
    CHECK(ages_loader_open("pcg", from, &plugin) == AGES_OK);
    ages_loader_binding bound = {};
    bound.size = sizeof bound;
    CHECK(ages_loader_get(plugin, &bound) == AGES_OK);

    Pcg pcg{Pcg::External{}};
    pcg.use(bound.desc, bound.ctx);
    pcg.asset(1, graph_blob());
    const ages_pcg_world w = pcg.world();
    set_sources(pcg, w);
    const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
    pcg.request(g, AGES_PCG_REQUEST_GENERATE);

    // Part of the way: some cells done, some in flight, some not started, and
    // queries outstanding.
    Scene scene;
    Run r;
    for (int i = 0; i < 6; ++i) pcg.wave(w, r, 1, 9, 2);
    pcg.answer(w, ground);
    for (int i = 0; i < 12; ++i) pcg.wave(w, r, 1, 9, 2);
    scene.follow(pcg, w);
    const ages_pcg_generator_info mid = pcg.info(g);
    CHECK(mid.cells_generated > 0 && mid.cells_generated < 16 && mid.cells_queued > 0);

    if (to) {
        expect_refused(plugin, pcg, g, PCG_SWAP_LIB_SCHEMA2, AGES_SWAP_STAGE_PREFLIGHT,
                       "cannot load the current state schema");
        expect_refused(plugin, pcg, g, PCG_SWAP_LIB_STRICTLOAD, AGES_SWAP_STAGE_LOAD_STATE, "swap rolled back");
        CHECK(ages_loader_get(plugin, &bound) == AGES_OK);
        ages_loader_pending* pending = nullptr;
        ages_loader_binding next = {};
        next.size = sizeof next;
        ages_swap_report report = {};
        report.size = sizeof report;
        report.version = AGES_SWAP_REPORT_VERSION;
        CHECK(ages_loader_swap_begin(plugin, to, &pending, &next, &report) == AGES_OK);
        const uint32_t before = bound.generation;
        pcg.use(next.desc, next.ctx);
        pcg.asset(1, graph_blob());
        CHECK(ages_loader_swap_commit(pending, &report) == AGES_OK);
        CHECK(report.stage == AGES_SWAP_STAGE_DONE && report.state_bytes > 0);
        CHECK(report.old_leaked_bytes == 0 && report.old_unloaded == 1);
        CHECK(ages_loader_get(plugin, &bound) == AGES_OK);
        CHECK(bound.generation == before + 1 && strstr(bound.desc->build_id, "variant 2"));
        pcg.use(bound.desc, bound.ctx);
        CHECK(pcg.info(g).cells_generated == mid.cells_generated);
        set_sources(pcg, w);
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
    }
    finish(pcg, w);
    scene.follow(pcg, w);
    CHECK(scene.errors == 0);
    CHECK(pcg.info(g).cells_generated == 16 && pcg.info(g).cells_dirty == 0);
    CHECK(scene.batches.size() == pcg.info(g).batch_count);
    CHECK(ages_loader_close(plugin) == AGES_OK);
    return scene.batches;
}

}  // namespace

int main()
{
    Host host;
    g_host = &host;
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = PCG_SWAP_STAGING;
    config.host = &host.api;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);

    const std::map<uint64_t, uint64_t> plain = generate(PCG_SWAP_LIB_1, nullptr);
    CHECK(plain.size() > 16);
    const std::map<uint64_t, uint64_t> swapped = generate(PCG_SWAP_LIB_1, PCG_SWAP_LIB_2);
    CHECK(swapped == plain);
    CHECK(host.blocks.load() == 0);
    printf("AGES-PASS pcg.swap (incompatible state schema refused at preflight and at load-state, old image kept)\n");
    return 0;
}
