// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.queries: each ray is fetched once, answers arrive out of order across two
// submits, and the node sees them in its own order.
#include "harness.hpp"

using namespace pcgtest;

namespace {

void hit_ground(const ages_pcg_query& q, ages_pcg_query_result& r)
{
    CHECK(q.kind == AGES_PCG_QUERY_RAY && q.direction.z == -1.0f);
    r.hit = 1;
    r.position = ages_pcg_dvec3{q.origin.x, q.origin.y, -2.5};
    r.normal = ages_vec3{0, 0, 1};
    r.distance = float(q.origin.z + 2.5);
}

}  // namespace

int main()
{
    {
        Graph graph;
        const uint32_t emit = graph.emit(40, 8);
        const uint32_t rays = graph.rays(2);
        const uint32_t spawn = graph.spawn();
        graph.edge(emit, "Out", rays, "In");
        graph.edge(rays, "Out", spawn, "In");

        Pcg pcg;
        pcg.asset(1, graph.build());
        const ages_pcg_world w = pcg.world();
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 32));
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        Run r = pcg.run(w);
        CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
        CHECK(pcg.info(g).state == AGES_PCG_GEN_STATE_WAITING);

        // Partial fetches never hand a query out twice.
        std::vector<ages_pcg_query> queries(200);
        uint32_t n = 0, total = 0;
        do {
            CHECK(pcg.api->queries_fetch(pcg.ctx, w, queries.data() + total, 33, &n) == AGES_OK);
            total += n;
        } while (n);
        CHECK(total == 4 * 40);
        for (uint32_t i = 0; i < total; ++i)
            for (uint32_t k = 0; k < i; ++k) CHECK(queries[i].query_id != queries[k].query_id);

        // Answer in reverse, in two submits, with a stray id among them.
        std::vector<ages_pcg_query_result> results;
        for (uint32_t i = total; i-- > 0;) {
            ages_pcg_query_result a = {};
            a.query_id = queries[i].query_id;
            hit_ground(queries[i], a);
            results.push_back(a);
        }
        ages_pcg_query_result stray = {};
        stray.query_id = 1u << 30;
        results.push_back(stray);
        CHECK(pcg.api->queries_submit(pcg.ctx, w, results.data(), 50) == AGES_OK);
        // Half-answered tasks stay put.
        r = pcg.run(w);
        CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
        CHECK(pcg.api->queries_submit(pcg.ctx, w, results.data() + 50, uint32_t(results.size()) - 50) == AGES_OK);
        r = pcg.run(w);
        // The second round.
        CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
        CHECK(pcg.answer(w, hit_ground) == 4 * 40);
        r = pcg.run(w);
        CHECK(r.status == AGES_PCG_STATUS_IDLE);

        Scene scene;
        scene.follow(pcg, w);
        CHECK(scene.errors == 0 && scene.added == 4 && scene.generated == 4 && scene.idle == 1);
        for (const auto& b : scene.batches) {
            const std::vector<ages_transform> t = pcg.read_batch(w, b.first);
            CHECK(t.size() == 40);
            for (const ages_transform& x : t) CHECK(x.pos.z == -2.5f);
        }

        // Nodes with host queries are never served from the cache.
        pcg.request(g, AGES_PCG_REQUEST_CLEANUP);
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        r = pcg.run(w);
        CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
        // Destroying the world with queries in flight leaks nothing.
        CHECK(pcg.api->world_destroy(pcg.ctx, w) == AGES_OK);
    }
    printf("AGES-PASS pcg.queries\n");
    return 0;
}
