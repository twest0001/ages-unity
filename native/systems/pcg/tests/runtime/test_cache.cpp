// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.cache: only what changed runs again.
#include "harness.hpp"

using namespace pcgtest;

int main()
{
    {
        // sources -> counter (content CRC) -> copy -> spawn, plus a parameter.
        Graph graph;
        const uint32_t src = graph.sources();
        const uint32_t counter = graph.counter();
        const uint32_t copy = graph.copy();
        const uint32_t spawn = graph.spawn();
        const ages_pcg_get_param_settings which = {stub_id("extra"), 0};
        const uint32_t param = graph.add(AGES_PCG_NODE_GET_PARAM, &which, sizeof which, ages::pcg::kGetParamPins);
        const int32_t none = 0;
        graph.param("extra", AGES_PCG_ATTR_I32, &none, 4);
        graph.edge(src, "Out", counter, "In");
        graph.edge(counter, "Out", copy, "In");
        graph.edge(param, "Out", copy, "In");
        graph.edge(copy, "Out", spawn, "In");

        Pcg pcg;
        CHECK(pcg.asset(1, graph.build()).error_count == 0);
        const ages_pcg_world w = pcg.world();
        pcg.volume(w, 5, 1, {8, -8, 0}, {4, 4, 4});  // inside cell (0, 0)
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        Run r = pcg.run(w);
        CHECK(r.stats.cells_completed == 16);
        Scene scene;
        scene.follow(pcg, w);
        CHECK(scene.added == 1);  // only the cell with a source emits points
        const ages_pcg_node_stat copy_before = pcg.stat(g, copy);
        const ages_pcg_node_stat counter_before = pcg.stat(g, counter);

        // A new revision whose dirty box covers everything. Cells that do not see
        // the source have the same inputs: every task comes from the cache.
        const ages_pcg_dbox everywhere = {{0, -64, -8}, {64, 0, 8}};
        pcg.volume(w, 5, 2, {8, -8, 0}, {4, 4, 4}, &everywhere);
        CHECK(pcg.info(g).cells_dirty == 16);
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        r = pcg.run(w);
        CHECK(r.stats.cells_completed == 16);
        // The one cell that sees it runs GET_SOURCES and the counter again; the
        // counter's output is unchanged, so nothing after it does.
        CHECK(r.stats.tasks_run == 2);
        CHECK(r.stats.tasks_cached > 16 * 3);
        CHECK(pcg.stat(g, counter).executions == counter_before.executions + 1);
        CHECK(pcg.stat(g, copy).executions == copy_before.executions);
        CHECK(pcg.stat(g, copy).cache_hits > copy_before.cache_hits);
        scene.follow(pcg, w);
        CHECK(scene.added == 0 && scene.changed == 0 && scene.removed == 0);

        // A change outside every other cell's reach regenerates only that cell.
        pcg.volume(w, 5, 3, {9, -9, 0}, {4, 4, 4});
        CHECK(pcg.info(g).cells_dirty == 1);
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        r = pcg.run(w);
        CHECK(r.stats.cells_completed == 1);

        // An unchanged cell: no task runs.
        const ages_pcg_dbox one = {{40, -56, -1}, {44, -52, 1}};
        pcg.volume(w, 5, 4, {9, -9, 0}, {4, 4, 4}, &one);
        CHECK(pcg.info(g).cells_dirty == 1);
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        r = pcg.run(w);
        CHECK(r.stats.cells_completed == 1 && r.stats.tasks_run == 0 && r.stats.tasks_cached > 0);

        // An equal revision is no change at all.
        pcg.volume(w, 5, 4, {40, -40, 0}, {4, 4, 4});
        CHECK(pcg.info(g).cells_dirty == 0);

        // A graph parameter reaches the nodes and changes the keys.
        const int32_t three = 3;
        const ages_pcg_attr_column column = {stub_id("extra"), AGES_PCG_ATTR_I32, {&three, 1, 4, 0}};
        ages_pcg_generator_desc d = Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16);
        d.param_count = 1;
        d.params = &column;
        CHECK(pcg.api->generator_update(pcg.ctx, g, &d) == AGES_OK);
        CHECK(pcg.info(g).cells_dirty == 16);
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        r = pcg.run(w);
        CHECK(r.stats.cells_completed == 16);
        scene.follow(pcg, w);
        CHECK(scene.added == 15 && scene.changed == 1);
        CHECK(pcg.info(g).instance_count == 16 * 3 + 1);

        // REGENERATE ignores the cache.
        pcg.request(g, AGES_PCG_REQUEST_REGENERATE);
        r = pcg.run(w);
        CHECK(r.stats.tasks_cached == 0 && r.stats.tasks_run > 16);
    }
    printf("AGES-PASS pcg.cache\n");
    return 0;
}
