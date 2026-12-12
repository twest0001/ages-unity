// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.dirty_cells: a moved volume marks exactly the cells that overlap the box of
// its old and new bounds, grown by the graph's influence margin.
#include "harness.hpp"

using namespace pcgtest;

namespace {

constexpr double kCell = 16.0;

struct Box {
    double x0, y0, x1, y1;  // along right (-y) and forward (x)
};

// The cells (right, forward) a box touches.
uint32_t overlapping(const Box& b)
{
    uint32_t n = 0;
    for (int cy = 0; cy < 4; ++cy)
        for (int cx = 0; cx < 4; ++cx) {
            const double x0 = cx * kCell < 1 ? 1 : cx * kCell, x1 = (cx + 1) * kCell > 63 ? 63 : (cx + 1) * kCell;
            const double y0 = cy * kCell < 1 ? 1 : cy * kCell, y1 = (cy + 1) * kCell > 63 ? 63 : (cy + 1) * kCell;
            n += b.x1 >= x0 && b.x0 <= x1 && b.y1 >= y0 && b.y0 <= y1;
        }
    return n;
}

// A volume at (right, forward) with half size h.
void place(Pcg& pcg, ages_pcg_world w, uint64_t revision, double right, double forward, double h)
{
    pcg.volume(w, 5, revision, {forward, -right, 0}, {h, h, 2});
}

}  // namespace

int main()
{
    for (const float margin : {0.0f, 9.0f}) {
        Graph graph;
        const uint32_t src = graph.sources();
        const uint32_t emit = graph.emit(8, 0, 7, nullptr, margin);
        const uint32_t spawn = graph.spawn();
        graph.edge(src, "Out", emit, "In");
        graph.edge(emit, "Out", spawn, "In");

        Pcg pcg;
        pcg.asset(1, graph.build());
        const ages_pcg_world w = pcg.world();
        place(pcg, w, 1, 8, 8, 3);
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        pcg.run(w);
        CHECK(pcg.info(g).cells_generated == 16 && pcg.info(g).cells_dirty == 0);

        double right = 8, forward = 8;
        const double moves[][2] = {{12, 8}, {24, 8}, {40, 56}, {40, 40}};
        uint64_t revision = 1;
        for (const auto& to : moves) {
            Box b;
            b.x0 = (right < to[0] ? right : to[0]) - 3 - margin;
            b.x1 = (right > to[0] ? right : to[0]) + 3 + margin;
            b.y0 = (forward < to[1] ? forward : to[1]) - 3 - margin;
            b.y1 = (forward > to[1] ? forward : to[1]) + 3 + margin;
            right = to[0];
            forward = to[1];
            place(pcg, w, ++revision, right, forward, 3);
            CHECK(pcg.info(g).cells_dirty == overlapping(b));
            pcg.request(g, AGES_PCG_REQUEST_REFRESH);
            const Run r = pcg.run(w);
            CHECK(r.stats.cells_completed == overlapping(b));
            CHECK(pcg.info(g).cells_dirty == 0);
        }

        // Removing the source dirties where it was.
        CHECK(pcg.api->source_remove(pcg.ctx, w, 5) == AGES_OK);
        CHECK(pcg.info(g).cells_dirty ==
              overlapping({right - 3 - margin, forward - 3 - margin, right + 3 + margin, forward + 3 + margin}));
    }
    printf("AGES-PASS pcg.dirty_cells\n");
    return 0;
}
