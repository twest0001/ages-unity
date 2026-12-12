// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.surface_sampler: the sampler is anchored to the world, so the same terrain
// gives the same points whatever the partition grid and the generator extents.
#include <stdio.h>

#include <algorithm>
#include <set>

#include "harness.hpp"

using namespace pcg_test;

namespace {

double terrain(double x, double y) { return 0.02 * x + 0.01 * y + 0.0004 * x * y; }

std::string line(const Point& p)
{
    char buffer[256];
    // Hex floats: the points must be equal bit for bit.
    snprintf(buffer, sizeof buffer, "%a %a %a %a %a %a %a %a %d", p.transform.pos.x, p.transform.pos.y,
             p.transform.pos.z, p.transform.rot.x, p.transform.rot.y, p.transform.rot.z, p.transform.rot.w,
             double(p.density), p.seed);
    return buffer;
}

// All points of the cells of size `grid` (0 = unpartitioned) covering a generator box.
std::multiset<std::string> sample(Vec3 centre, Vec3 half, double grid, const Box& only)
{
    Harness h;
    Data* ground = h.heightfield(-16, -16, 81, 81, 2, terrain);
    ages_pcg_surface_sampler_settings s;
    memcpy(&s, h.reg.find(AGES_PCG_NODE_SURFACE_SAMPLER)->default_settings, sizeof s);
    s.points_per_square_meter = 0.2f;
    std::multiset<std::string> out;
    const auto run = [&] {
        const Result r = h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{ground}});
        CHECK(r.ok);
        for (const Data* d : r.out[0]) {
            const PointArray& a = as_points(d)->points;
            for (uint32_t i = 0; i < a.size(); ++i) {
                const Point p = a.get(i);
                const Vec3 at = p.transform.pos;
                if (at.x >= only.min.x && at.x < only.max.x && at.y >= only.min.y && at.y < only.max.y)
                    out.insert(line(p));
            }
        }
    };
    h.set_generator(centre, half);
    if (grid == 0) {
        run();
        return out;
    }
    const int32_t x0 = int32_t(floor((centre.x - half.x) / grid)), x1 = int32_t(floor((centre.x + half.x) / grid));
    const int32_t y0 = int32_t(floor((centre.y - half.y) / grid)), y1 = int32_t(floor((centre.y + half.y) / grid));
    for (int32_t y = y0; y <= y1; ++y)
        for (int32_t x = x0; x <= x1; ++x) {
            h.set_generator(centre, half);
            h.set_cell(x, y, grid);
            run();
        }
    return out;
}

}  // namespace

int main()
{
    const Box everywhere = {{-1e9, -1e9, -1e9}, {1e9, 1e9, 1e9}};
    const Vec3 centre = v3(48, 40, 0), half = v3(56, 48, 50);
    const std::multiset<std::string> whole = sample(centre, half, 0, everywhere);
    // About 0.2 points per square metre over 112 x 96 m.
    CHECK(whole.size() > 1500 && whole.size() < 2600);
    CHECK(std::set<std::string>(whole.begin(), whole.end()).size() == whole.size());
    CHECK(sample(centre, half, 32, everywhere) == whole);
    CHECK(sample(centre, half, 128, everywhere) == whole);

    // A second, smaller generator elsewhere: equal where the two overlap, away
    // from either box's edge (a point is kept if it is inside the generator box).
    const Vec3 other_centre = v3(70, 20, 0), other_half = v3(48, 33, 50);
    const Box overlap = {{22, -8, -50}, {104, 53, 50}};
    const std::multiset<std::string> a = sample(centre, half, 0, overlap);
    CHECK(a.size() > 800);
    CHECK(sample(other_centre, other_half, 0, overlap) == a);
    CHECK(sample(other_centre, other_half, 32, overlap) == a);
    printf("AGES-PASS pcg.surface_sampler\n");
    return 0;
}
