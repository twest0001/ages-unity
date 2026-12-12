// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.events: batch events follow the content of the batches, nothing else.
#include "harness.hpp"

using namespace pcgtest;

int main()
{
    {
        Pcg pcg;
        pcg.asset(1, scatter_graph());
        const ages_pcg_world w = pcg.world();
        pcg.volume(w, 5, 1, {8, -8, 0}, {6, 6, 6});
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        Run r = pcg.run(w);
        CHECK(r.status == AGES_PCG_STATUS_IDLE);
        CHECK(r.stats.cells_completed == 16);

        Scene scene;
        scene.follow(pcg, w);
        CHECK(scene.added == 16 && scene.changed == 0 && scene.removed == 0);
        CHECK(scene.generated == 16 && scene.idle == 1 && scene.errors == 0);
        CHECK(pcg.info(g).batch_count == 16 && pcg.info(g).instance_count == 16 * 24);
        const std::map<uint64_t, uint64_t> first = scene.batches;

        // Instances come out relative to an origin, in floats.
        const uint64_t id = first.begin()->first;
        const ages_pcg_batch_info info = pcg.batch(w, id);
        CHECK(info.custom_float_count == 1 && info.asset_id == 1000 && info.kind == AGES_PCG_BATCH_INSTANCES);
        std::vector<ages_transform> t(info.instance_count);
        std::vector<float> custom(info.instance_count);
        std::vector<int32_t> seeds(info.instance_count);
        uint32_t n = 0;
        const ages_pcg_dvec3 origin = {100, 0, 0};
        CHECK(pcg.api->batch_read(pcg.ctx, w, id, 4, &origin, ages_view{t.data(), t.size(), sizeof t[0], 0},
                                  ages_view{custom.data(), custom.size(), 4, 0},
                                  ages_view{seeds.data(), seeds.size(), 4, 0}, &n) == AGES_OK);
        CHECK(n == info.instance_count - 4);
        for (uint32_t i = 0; i < n; ++i) {
            const double x = double(t[i].pos.x) + origin.x;
            CHECK(x >= info.bounds.min.x - 1e-3 && x <= info.bounds.max.x + 1e-3);
            CHECK(custom[i] >= 0.5f);
        }

        // Regenerating, with and without the cache, changes nothing.
        pcg.request(g, AGES_PCG_REQUEST_REGENERATE);
        r = pcg.run(w);
        CHECK(r.stats.cells_completed == 16 && r.stats.tasks_cached == 0);
        scene.follow(pcg, w);
        CHECK(scene.added == 0 && scene.changed == 0 && scene.removed == 0 && scene.generated == 16);
        CHECK(scene.batches == first);

        // The volume moves inside its cell: new content, same batch id.
        pcg.volume(w, 5, 2, {6, -6, 0}, {4, 4, 6});
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        pcg.run(w);
        scene.follow(pcg, w);
        CHECK(scene.changed == 1 && scene.added == 0 && scene.removed == 0);
        CHECK(scene.batches.size() == first.size());
        uint32_t differ = 0;
        for (const auto& b : scene.batches) {
            CHECK(first.count(b.first));
            differ += first.at(b.first) != b.second;
        }
        CHECK(differ == 1);

        // Cleanup removes every batch.
        pcg.request(g, AGES_PCG_REQUEST_CLEANUP);
        pcg.run(w);
        scene.follow(pcg, w);
        CHECK(scene.removed == 16 && scene.cleaned == 16 && scene.batches.empty());
        uint32_t none = 0;
        CHECK(pcg.api->batch_read(pcg.ctx, w, id, 0, nullptr, ages_view{}, ages_view{}, ages_view{}, &none) ==
              AGES_ERR_NOT_FOUND);

        // A failing node reports an error and produces no batches.
        Graph bad;
        const uint32_t emit = bad.emit(4);
        const uint32_t fail = bad.fail();
        const uint32_t spawn = bad.spawn();
        bad.edge(emit, "Out", fail, "In");
        bad.edge(fail, "Out", spawn, "In");
        pcg.asset(2, bad.build());
        const ages_pcg_generator g2 = pcg.generator(w, Pcg::gen_desc(2));
        pcg.host.quiet = true;
        pcg.request(g2, AGES_PCG_REQUEST_GENERATE);
        pcg.run(w);
        pcg.host.quiet = false;
        scene.follow(pcg, w);
        CHECK(scene.errors == 1 && scene.added == 0 && scene.generated == 1);
        CHECK(pcg.info(g2).error_count == 1);

        // Destroying a generator removes what it published.
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        pcg.run(w);
        scene.follow(pcg, w);
        CHECK(scene.added == 16);
        CHECK(pcg.api->generator_destroy(pcg.ctx, g) == AGES_OK);
        scene.follow(pcg, w);
        CHECK(scene.removed == 16 && scene.batches.empty());
    }
    {
        // A node with the debug flag also publishes a DEBUG batch of its points.
        Pcg pcg;
        Graph g;
        const uint32_t src = g.sources();
        const uint32_t emit = g.emit(12);
        g.nodes[emit].flags |= AGES_PCG_NODEF_DEBUG;
        const uint32_t spawn = g.spawn();
        g.edge(src, "Out", emit, "In");
        g.edge(emit, "Out", spawn, "In");
        pcg.asset(3, g.build());
        const ages_pcg_world w = pcg.world();
        pcg.volume(w, 5, 1, {8, -8, 0}, {6, 6, 6});
        const ages_pcg_generator gen = pcg.generator(w, Pcg::gen_desc(3));
        pcg.request(gen, AGES_PCG_REQUEST_GENERATE);
        pcg.run(w);
        Scene scene;
        scene.follow(pcg, w);
        uint32_t debug = 0, instances = 0;
        for (const auto& b : scene.batches) {
            const ages_pcg_batch_info info = pcg.batch(w, b.first);
            if (info.kind == AGES_PCG_BATCH_DEBUG) debug += info.instance_count;
            if (info.kind == AGES_PCG_BATCH_INSTANCES) instances += info.instance_count;
        }
        if (debug != instances || debug == 0) fprintf(stderr, "debug %u instances %u\n", debug, instances);
        CHECK(debug > 0 && debug == instances);
    }
    printf("AGES-PASS pcg.events\n");
    return 0;
}
