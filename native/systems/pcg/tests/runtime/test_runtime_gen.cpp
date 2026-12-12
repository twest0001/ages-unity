// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.runtime_gen: with equal generation and cleanup radii the generated cells
// are exactly those within the radius of a moving source, every frame.
#include <math.h>

#include <set>
#include <utility>

#include "harness.hpp"

using namespace pcgtest;

namespace {

constexpr double kCell = 16.0, kRadius = 24.0;
constexpr int kCells = 16;  // per side

// Cells (right, forward) whose square, clipped to the generator, is within reach.
std::set<std::pair<int, int>> expected(const std::vector<ages_pcg_gen_source>& sources)
{
    std::set<std::pair<int, int>> out;
    for (int y = 0; y < kCells; ++y)
        for (int x = 0; x < kCells; ++x)
            for (const ages_pcg_gen_source& s : sources) {
                const double right = -s.position.y, forward = s.position.x;
                const double dx = fmax(fmax(x * kCell - right, right - (x + 1) * kCell), 0.0);
                const double dy = fmax(fmax(y * kCell - forward, forward - (y + 1) * kCell), 0.0);
                const double radius = kRadius * (s.radius_scale > 0 ? s.radius_scale : 1);
                if (sqrt(dx * dx + dy * dy) <= radius) out.insert({x, y});
            }
    return out;
}

ages_pcg_gen_source source(uint64_t id, double right, double forward, float scale = 0)
{
    ages_pcg_gen_source s = {};
    s.id = id;
    s.position = ages_pcg_dvec3{forward, -right, 3};
    s.direction = ages_vec3{1, 0, 0};
    s.flags = AGES_PCG_GENSRC_HAS_DIRECTION;
    s.radius_scale = scale;
    return s;
}

}  // namespace

int main()
{
    {
        Graph graph;
        const uint32_t emit = graph.emit(4);
        const uint32_t spawn = graph.spawn();
        graph.edge(emit, "Out", spawn, "In");
        graph.radius(16, kRadius, kRadius);

        Pcg pcg;
        pcg.asset(1, graph.build());
        const ages_pcg_world w = pcg.world();
        ages_pcg_generator_desc d = Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED | AGES_PCG_GEN_RUNTIME, 16);
        d.transform.pos = ages_pcg_dvec3{128, -128, 0};
        d.half_extents = ages_pcg_dvec3{127, 127, 8};
        const ages_pcg_generator g = pcg.generator(w, d);

        std::set<std::pair<int, int>> have;
        Scene scene;
        uint32_t cleaned = 0;
        for (int frame = 0; frame < 40; ++frame) {
            std::vector<ages_pcg_gen_source> sources = {source(1, 10 + frame * 5.3, 20 + frame * 2.1)};
            if (frame > 20) sources.push_back(source(2, 200 - frame, 200, 0.5f));
            CHECK(pcg.api->gen_sources_set(pcg.ctx, w, sources.data(), uint32_t(sources.size())) == AGES_OK);
            const Run r = pcg.run(w);
            CHECK(r.status == AGES_PCG_STATUS_IDLE);
            for (const ages_pcg_event& e : pcg.events(w)) {
                if (e.kind == AGES_PCG_EVENT_CELL_GENERATED) have.insert({e.cell.x, e.cell.y});
                if (e.kind == AGES_PCG_EVENT_CELL_CLEANED) cleaned += uint32_t(have.erase({e.cell.x, e.cell.y}));
            }
            CHECK(have == expected(sources));
            CHECK(pcg.info(g).cells_generated == have.size() && pcg.info(g).batch_count == have.size());
        }
        CHECK(cleaned > 0);

        // Cells start nearest first, a few per frame when asked.
        CHECK(pcg.api->gen_sources_set(pcg.ctx, w, nullptr, 0) == AGES_OK);
        pcg.run(w);
        pcg.events(w);
        CHECK(pcg.info(g).batch_count == 0);
        const ages_pcg_gen_source here = source(1, 40, 40);
        CHECK(pcg.api->gen_sources_set(pcg.ctx, w, &here, 1) == AGES_OK);
        Run r;
        CHECK(pcg.wave(w, r, 1, 0, 1));
        while (r.stats.cells_completed == 0) CHECK(pcg.wave(w, r, 1, 0, 1));
        bool first = true;
        for (const ages_pcg_event& e : pcg.events(w)) {
            if (e.kind != AGES_PCG_EVENT_CELL_GENERATED || !first) continue;
            CHECK(e.cell.x == 2 && e.cell.y == 2);  // the cell the source is in
            first = false;
        }
        CHECK(!first);
    }
    printf("AGES-PASS pcg.runtime_gen\n");
    return 0;
}
