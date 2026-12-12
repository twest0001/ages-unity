// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hand-computed placement tables for the square (aligned, unaligned) and loose
// (2D, 3D) grids, including exact cell edges and the quarter-cell overhang.
#include <stdint.h>

#include "epic/grid_loose.hpp"
#include "tests/gen_support.hpp"

namespace {

using namespace ages::stream;
using gentest::report;

constexpr int32_t kAlways = INT32_MAX;

// ---- square ------------------------------------------------------------------
// Ground box [u0,u1]x[v0,v1] -> (level, coord). Cell 100, origin 0, world
// [-200,200]: grid size 4, three levels, the top one always loaded.
struct SquareCase {
    double u0, v0, u1, v1;
    int32_t level, cu, cv;
};

void check_square(bool aligned, const SquareCase* cases, int count)
{
    const double origin[2] = {0, 0}, lo[2] = {-200, -200}, hi[2] = {200, 200};
    SquareGrid g;
    REQUIRE(square_grid_init(&g, origin, 100.0, lo, hi, aligned));
    EXPECT(g.grid_size == 4 && g.level_count == 3);
    EXPECT(square_level_size(g, 0) == (aligned ? 4 : 5));
    EXPECT(square_level_size(g, 1) == (aligned ? 2 : 3));
    EXPECT(square_level_size(g, 2) == 1);  // the top level is never offset
    for (int i = 0; i < count; ++i) {
        const SquareCase& c = cases[i];
        const double min[2] = {c.u0, c.v0}, max[2] = {c.u1, c.v1};
        const GridPlacement p = square_place(g, min, max, false);
        const bool ok = p.level == c.level && p.coord[0] == c.cu && p.coord[1] == c.cv && p.coord[2] == 0 &&
                        p.always_loaded == (c.level == kAlways);
        if (!ok)
            fprintf(stderr, "square %s case %d: level %d (%d,%d)\n", aligned ? "aligned" : "unaligned", i, p.level,
                    p.coord[0], p.coord[1]);
        EXPECT(ok);
        if (p.always_loaded) continue;
        // The cell box contains the content.
        EXPECT(p.cell_min[0] <= c.u0 && p.cell_max[0] >= c.u1);
        EXPECT(p.cell_min[1] <= c.v0 && p.cell_max[1] >= c.v1);
        const double size = 100.0 * (1 << c.level);
        EXPECT(p.cell_max[0] - p.cell_min[0] == size);
        EXPECT(p.cell_min[0] == size * (c.cu - (aligned ? 0.0 : 0.5)));
    }
}

void square_aligned()
{
    const SquareCase cases[] = {
        {10, 10, 90, 90, 0, 0, 0},            // inside one cell
        {-90, 10, -10, 90, 0, -1, 0},         // negative side
        {0, 10, 99, 90, 0, 0, 0},             // min exactly on an edge: that cell
        {0, 10, 100, 90, 1, 0, 0},            // max exactly on an edge: promoted
        {-10, -10, 10, 10, kAlways, 0, 0},    // straddles the origin at every level
        {100, 100, 200, 200, 0, 1, 1},        // max on the world edge is clamped
        {110, -190, 190, -110, 0, 1, -2},     // corner cell
        {20, 20, 170, 90, 1, 0, 0},           // longer than a level-0 cell
        {-200, -200, 200, 200, kAlways, 0, 0},// the whole world
    };
    check_square(true, cases, int(sizeof cases / sizeof *cases));
    report("gen.grid.square_aligned", "9 boxes, level sizes 4/2/1, edge and top-level cases");
}

void square_unaligned()
{
    // Level 0 cells are [(g - 0.5) * 100, (g + 0.5) * 100); level 1 the same at 200.
    const SquareCase cases[] = {
        {10, 10, 40, 40, 0, 0, 0},
        {-10, -10, 10, 10, 0, 0, 0},         // straddles the origin: stays low
        {40, 10, 60, 40, 1, 0, 0},           // straddles 50
        {50, 10, 90, 40, 0, 1, 0},           // min exactly on an edge
        {-50, 10, -10, 40, 0, 0, 0},         // min on the lower edge belongs to the cell
        {10, 10, 50, 40, 1, 0, 0},           // max exactly on an edge: promoted
        {-60, 10, 50, 40, 1, 0, 0},          // longer than a level-0 cell
        {90, -110, 110, -90, 0, 1, -1},
        {90, 10, 310, 40, kAlways, 0, 0},    // only the top level is long enough
    };
    check_square(false, cases, int(sizeof cases / sizeof *cases));
    report("gen.grid.square_unaligned", "9 boxes, level sizes 5/3/1, half-cell offsets and edges");
}

void square_other()
{
    // Level count from the world bounds: 2 * ceil(extent / cell), next power of two.
    const double origin[2] = {0, 0}, lo[2] = {-10, -10}, hi[2] = {900, 10};
    SquareGrid g;
    REQUIRE(square_grid_init(&g, origin, 100.0, lo, hi, true));
    EXPECT(g.grid_size == 32 && g.level_count == 6);  // 2 * 9 = 18 -> 32
    REQUIRE(square_grid_init(&g, origin, 100.0, nullptr, nullptr, true));
    EXPECT(g.grid_size == 1 && g.level_count == 1);
    const double min[2] = {10, 10}, max[2] = {20, 20};
    EXPECT(square_place(g, min, max, false).always_loaded);
    const double far[2] = {1e30, 0};
    EXPECT(!square_grid_init(&g, origin, 100.0, lo, far, true));
    // By location: the level-0 cell under the centre, whatever the size.
    const double wlo[2] = {-200, -200}, whi[2] = {200, 200};
    REQUIRE(square_grid_init(&g, origin, 100.0, wlo, whi, true));
    const double bmin[2] = {-100, 10}, bmax[2] = {180, 150};  // centre (40, 80)
    const GridPlacement p = square_place(g, bmin, bmax, true);
    EXPECT(!p.always_loaded && p.level == 0 && p.coord[0] == 0 && p.coord[1] == 0);
    report("gen.grid.square_setup", "level counts, empty world, oversized world, by-location");
}

// ---- loose -------------------------------------------------------------------
struct LooseCase {
    double u0, v0, h0, u1, v1, h1;
    int32_t level, cu, cv, ch;
};

void check_loose(bool is_3d, const LooseCase* cases, int count)
{
    const LooseGrid g = {{0, 0, 0}, 100.0, is_3d};
    for (int i = 0; i < count; ++i) {
        const LooseCase& c = cases[i];
        const double min[3] = {c.u0, c.v0, c.h0}, max[3] = {c.u1, c.v1, c.h1};
        GridPlacement p;
        REQUIRE(loose_place(g, min, max, false, &p));
        const bool ok = p.level == c.level && p.coord[0] == c.cu && p.coord[1] == c.cv && p.coord[2] == c.ch &&
                        !p.always_loaded;
        if (!ok)
            fprintf(stderr, "loose %s case %d: level %d (%d,%d,%d)\n", is_3d ? "3D" : "2D", i, p.level, p.coord[0],
                    p.coord[1], p.coord[2]);
        EXPECT(ok);
        const double size = 100.0 * double(int64_t(1) << c.level);
        EXPECT(p.cell_min[0] == c.cu * size && p.cell_max[0] == (c.cu + 1) * size);
        EXPECT(p.cell_min[2] == (is_3d ? c.ch * size : 0.0));
    }
}

void loose_2d()
{
    const LooseCase cases[] = {
        {10, 10, 0, 60, 60, 5, 0, 0, 0, 0},
        {0, 0, 0, 100, 100, 0, 0, 0, 0, 0},           // exactly one cell long
        {50, 0, 0, 150, 10, 0, 0, 1, 0, 0},           // centre on an edge
        {-130, -130, 0, -110, -110, 0, 0, -2, -2, 0},
        {-10, 10, 0, 110, 20, 0, 0, 0, 0, 0},         // overhang 10 < 25: dropped to level 0
        {-24, 10, 0, 124, 20, 0, 0, 0, 0, 0},         // overhang 24 < 25
        {-25, 10, 0, 125, 20, 0, 1, 0, 0, 0},         // overhang exactly cell/4: stays
        {80, 10, 0, 230, 20, 0, 1, 0, 0, 0},          // overhang 30 on one side
        {0, 10, 0, 450, 20, 0, 3, 0, 0, 0},           // ceil(log2 4.5) = 3
        {-5, 10, 0, 405, 20, 0, 2, 0, 0, 0},          // overhang 5 at level 2
        {10, 10, -5000, 60, 60, 5000, 0, 0, 0, 0},    // height is ignored
    };
    check_loose(false, cases, int(sizeof cases / sizeof *cases));
    report("gen.grid.loose_2d", "11 boxes, centre-on-edge and cell/4 overhang cases");
}

void loose_3d()
{
    const LooseCase cases[] = {
        {10, 10, 10, 60, 60, 60, 0, 0, 0, 0},
        {10, 10, 0, 30, 30, 150, 1, 0, 0, 0},           // tall: overhang 50
        {10, 10, -10, 30, 30, 110, 0, 0, 0, 0},         // tall: overhang 10, dropped
        {10, 10, -150, 30, 30, -120, 0, 0, 0, -2},
        {10, 10, 50, 30, 30, 150, 0, 0, 0, 1},          // height centre on an edge
        {10, 10, -25, 30, 30, 125, 1, 0, 0, 0},         // height overhang exactly cell/4
        {-250, 310, 700, -230, 330, 720, 0, -3, 3, 7},
    };
    check_loose(true, cases, int(sizeof cases / sizeof *cases));
    report("gen.grid.loose_3d", "7 boxes, height placement and overhang cases");
}

void loose_other()
{
    const LooseGrid g = {{1000, -1000, 0}, 100.0, false};
    const double min[3] = {1010, -990, 0}, max[3] = {1020, -980, 0};
    GridPlacement p;
    REQUIRE(loose_place(g, min, max, false, &p));
    EXPECT(p.level == 0 && p.coord[0] == 0 && p.coord[1] == 0);  // origin is honoured
    const double big_min[3] = {1000, -1000, 0}, big_max[3] = {1900, -990, 0};
    REQUIRE(loose_place(g, big_min, big_max, true, &p));  // by location: level 0 under the centre
    EXPECT(p.level == 0 && p.coord[0] == 4 && p.coord[1] == 0);
    const double far_min[3] = {1e30, 0, 0}, far_max[3] = {1e30, 0, 0};
    EXPECT(!loose_place(g, far_min, far_max, false, &p));
    report("gen.grid.loose_setup", "origin, by-location, coordinate overflow");
}

}  // namespace

int main()
{
    square_aligned();
    square_unaligned();
    square_other();
    loose_2d();
    loose_3d();
    loose_other();
    return gentest::finish();
}
