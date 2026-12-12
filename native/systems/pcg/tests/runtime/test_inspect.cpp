// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Inspection, node statistics, exec_run_blocking and the descriptor's limits.
#include "harness.hpp"

using namespace pcgtest;

namespace {

ages_result AGES_CALL discard(void*, const void*, uint64_t) { return AGES_OK; }

// A whole session that tolerates every call failing.
void oom_session(Pcg& pcg, const std::vector<uint8_t>& blob)
{
    ages_pcg_asset_info info = {};
    info.size = sizeof info;
    pcg.api->asset_register(pcg.ctx, 1, ages_cview{blob.data(), blob.size(), 1, 0}, &info);
    ages_pcg_world_desc wd = {};
    wd.size = sizeof wd;
    wd.version = AGES_PCG_WORLD_DESC_VERSION;
    wd.flags = AGES_PCG_WORLD_KEEP_INSPECTION;
    ages_pcg_world w = {};
    if (pcg.api->world_create(pcg.ctx, &wd, &w) != AGES_OK) return;

    ages_pcg_volume_desc v = {};
    v.size = sizeof v;
    v.version = AGES_PCG_VOLUME_DESC_VERSION;
    v.half_extents = ages_pcg_dvec3{8, 8, 8};
    ages_pcg_source_desc s = {};
    s.size = sizeof s;
    s.version = AGES_PCG_SOURCE_DESC_VERSION;
    s.source_id = 5;
    s.revision = 1;
    s.kind = AGES_PCG_SOURCE_VOLUME;
    s.tag_count = 1;
    s.tags[0] = stub_id("area");
    s.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
    s.transform.pos = ages_pcg_dvec3{16, -16, 0};
    s.transform.scale = ages_pcg_dvec3{1, 1, 1};
    s.kind_desc = &v;
    pcg.api->source_set(pcg.ctx, w, &s);

    const ages_pcg_generator_desc d = Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 32);
    ages_pcg_generator g = {};
    if (pcg.api->generator_create(pcg.ctx, w, &d, &g) != AGES_OK) return;
    pcg.api->inspect_set(pcg.ctx, g, 3, 1);
    pcg.api->generator_request(pcg.ctx, g, AGES_PCG_REQUEST_GENERATE, nullptr);
    for (int round = 0; round < 40; ++round) {
        int32_t status = AGES_PCG_STATUS_IDLE;
        if (pcg.api->exec_run_blocking(pcg.ctx, w, 0, &status) != AGES_OK) continue;
        if (status != AGES_PCG_STATUS_WAITING_HOST) continue;
        ages_pcg_query queries[64];
        ages_pcg_query_result results[64] = {};
        uint32_t n = 0;
        pcg.api->queries_fetch(pcg.ctx, w, queries, 64, &n);
        for (uint32_t i = 0; i < n; ++i) {
            results[i].query_id = queries[i].query_id;
            results[i].hit = 1;
            results[i].position = queries[i].origin;
        }
        pcg.api->queries_submit(pcg.ctx, w, results, n);
    }
    ages_pcg_event events[32];
    uint32_t n = 0;
    pcg.api->events_drain(pcg.ctx, w, events, 32, &n);
    const ages_writer writer = {nullptr, discard};
    pcg.desc->state_save(pcg.ctx, &writer);
    pcg.api->generator_destroy(pcg.ctx, g);
    pcg.api->world_destroy(pcg.ctx, w);
}

}  // namespace

int main()
{
    {
        Graph graph;
        const uint32_t emit = graph.emit(30, 4);
        const uint32_t spawn = graph.spawn();
        graph.edge(emit, "Out", spawn, "In");

        Pcg pcg;
        pcg.host.workers = 4;
        pcg.asset(1, graph.build());
        const ages_pcg_world w = pcg.world(AGES_PCG_WORLD_KEEP_INSPECTION);
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1));
        CHECK(pcg.api->inspect_set(pcg.ctx, g, emit, 1) == AGES_OK);
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        int32_t status = -1;
        CHECK(pcg.api->exec_run_blocking(pcg.ctx, w, 0, &status) == AGES_OK);
        CHECK(status == AGES_PCG_STATUS_IDLE);
        CHECK(pcg.info(g).batch_count == 1 && pcg.info(g).state == AGES_PCG_GEN_STATE_IDLE);

        uint32_t n = 0;
        CHECK(pcg.api->inspect_data(pcg.ctx, g, nullptr, emit, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 1);
        ages_pcg_data_info data = {};
        CHECK(pcg.api->inspect_data(pcg.ctx, g, nullptr, emit, &data, 1, &n) == AGES_OK);
        CHECK(data.kind == AGES_PCG_DATA_POINT && data.element_count == 30 && data.pin_label == stub_id("Out"));
        ages_pcg_attr_info attribute = {};
        CHECK(pcg.api->inspect_attributes(pcg.ctx, g, nullptr, emit, 0, &attribute, 1, &n) == AGES_OK && n == 1);
        std::vector<ages_pcg_point> points(20);
        uint64_t got = 0;
        CHECK(pcg.api->inspect_points(pcg.ctx, g, nullptr, emit, 0, 15,
                                      ages_view{points.data(), points.size(), sizeof points[0], 0}, &got) == AGES_OK);
        CHECK(got == 15);
        std::vector<float> density(64);
        CHECK(pcg.api->inspect_values(pcg.ctx, g, nullptr, emit, 0, attribute.name_id, 0,
                                      ages_view{density.data(), density.size(), 4, 0}, &got) == AGES_OK);
        CHECK(got == 30 && density[0] == 0.5f);
        CHECK(pcg.api->inspect_data(pcg.ctx, g, nullptr, spawn, &data, 1, &n) == AGES_OK && n == 0);

        CHECK(pcg.stat(g, emit).executions == 1 && pcg.stat(g, emit).elements_out == 30);

        CHECK(pcg.api->inspect_set(pcg.ctx, g, emit, 0) == AGES_OK);
        CHECK(pcg.api->inspect_data(pcg.ctx, g, nullptr, emit, &data, 1, &n) == AGES_OK && n == 0);

        // A world without inspection says so.
        const ages_pcg_world plain = pcg.world();
        const ages_pcg_generator g2 = pcg.generator(plain, Pcg::gen_desc(1));
        CHECK(pcg.api->inspect_set(pcg.ctx, g2, emit, 1) == AGES_ERR_STATE);

        // Calls out of order and with bad arguments are refused.
        ages_pcg_exec_stats stats = {};
        stats.size = sizeof stats;
        CHECK(pcg.api->exec_end(pcg.ctx, w, &stats) == AGES_ERR_STATE);
        CHECK(pcg.api->exec_run_range(pcg.ctx, w, 0, 1, 0) == AGES_ERR_STATE);
        CHECK(pcg.api->exec_begin(pcg.ctx, ages_pcg_world{0}, nullptr, nullptr) == AGES_ERR_INVALID_HANDLE);
        CHECK(pcg.api->generator_request(pcg.ctx, ages_pcg_generator{12345}, AGES_PCG_REQUEST_GENERATE, nullptr) ==
              AGES_ERR_INVALID_HANDLE);

        int64_t value = 0;
        CHECK(pcg.desc->query(pcg.ctx, "max_custom_floats", &value) == AGES_OK && value == AGES_PCG_MAX_CUSTOM_FLOATS);
        CHECK(pcg.desc->query(pcg.ctx, "nothing", &value) == AGES_ERR_NOT_FOUND);
    }
    // Running out of memory anywhere neither crashes nor leaks: refuse the nth
    // allocation (alone, or with every later one), for each n until nothing is
    // refused.
    for (const bool once : {false, true}) {
        Graph graph;
        const uint32_t src = graph.sources();
        const uint32_t emit = graph.emit(6, 2);
        const uint32_t rays = graph.rays();
        const uint32_t spawn = graph.spawn();
        graph.edge(src, "Out", emit, "In");
        graph.edge(emit, "Out", rays, "In");
        graph.edge(rays, "Out", spawn, "In");
        const std::vector<uint8_t> blob = graph.build();
        long budget = 0;
        for (;; ++budget) {
            CHECK(budget < 20000);
            Pcg pcg;
            pcg.host.quiet = true;
            pcg.host.fail_once = once;
            pcg.host.fail_after = budget;
            oom_session(pcg, blob);
            pcg.host.fail_after = -1;
            if (!pcg.host.failed.load()) break;
        }
        CHECK(budget > 50);
    }
    printf("AGES-PASS pcg.inspect\n");
    return 0;
}
