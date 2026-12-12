// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Sector against box: spheres, sectors up to 180 degrees and wider ones.
#include <math.h>
#include <stdio.h>

#include "ages/core/dmath.hpp"
#include "ages/core/rng.hpp"
#include "epic/stream_shapes.hpp"
#include "tests/test_support.hpp"

using namespace ages::stream;
namespace dm = ages::dmath;

namespace {

float uniform(ages::Rng& rng, float lo, float hi)
{
    return lo + (hi - lo) * (float(rng.next_below(1u << 20)) / float(1u << 20));
}

bool hit(float axis_deg, float angle_deg, float radius, float x0, float y0, float x1, float y1)
{
    const float a = axis_deg * dm::kPi / 180.0f;
    const SectorTest t = make_sector_test(cosf(a), sinf(a), angle_deg * dm::kPi / 180.0f);
    const float lo[2] = {x0, y0}, hi[2] = {x1, y1};
    return sector_intersects_box(t, 0, 0, radius, lo, hi);
}

}  // namespace

int main()
{
    // Sphere: radius only.
    CHECK(hit(0, 360, 10, 5, -1, 6, 1));
    CHECK(hit(0, 360, 10, -6, -1, -5, 1));
    CHECK(!hit(0, 360, 10, 11, 0, 12, 1));
    // 90 degrees facing +u.
    CHECK(hit(0, 90, 10, 5, -1, 6, 1));
    CHECK(!hit(0, 90, 10, -6, -1, -5, 1));   // behind
    CHECK(!hit(0, 90, 10, -1, 5, 1, 6));     // to the side
    CHECK(hit(0, 90, 10, -1, -1, 1, 1));     // around the centre
    CHECK(hit(0, 90, 10, 4, 3, 6, 8));       // straddles the edge
    CHECK(!hit(0, 90, 10, 11, -1, 12, 1));   // too far
    // 270 degrees facing +u: only the quarter straight behind is cut out.
    CHECK(!hit(0, 270, 10, -8, -1, -6, 1));
    CHECK(hit(0, 270, 10, -1, 5, 1, 6));
    CHECK(hit(0, 270, 10, -6, 4, -4, 8));
    CHECK(hit(0, 350, 10, -8, -1, -6, 1) == true || !hit(0, 350, 10, -8, -0.1f, -6, 0.1f));

    // No false negatives: a box with a sample point inside the sector is reported.
    ages::Rng rng(11);
    uint32_t inside_boxes = 0, rejected = 0;
    for (int n = 0; n < 20000; ++n) {
        const float axis = uniform(rng, 0, dm::kTwoPi);
        const float angle = n % 2 ? uniform(rng, 0.05f, dm::kPi) : uniform(rng, dm::kPi, dm::kTwoPi - 0.01f);
        const float radius = uniform(rng, 1, 20);
        float lo[2], hi[2];
        for (int a = 0; a < 2; ++a) {
            lo[a] = uniform(rng, -25, 25);
            hi[a] = lo[a] + uniform(rng, 0.1f, 15);
        }
        const SectorTest t = make_sector_test(cosf(axis), sinf(axis), angle);
        const bool got = sector_intersects_box(t, 0, 0, radius, lo, hi);
        bool any = false;
        for (int i = 0; i <= 24 && !any; ++i)
            for (int j = 0; j <= 24 && !any; ++j) {
                const float x = lo[0] + (hi[0] - lo[0]) * float(i) / 24.0f;
                const float y = lo[1] + (hi[1] - lo[1]) * float(j) / 24.0f;
                const float d = sqrtf(x * x + y * y);
                if (d > radius * 0.999f || d < 0.01f) continue;
                const float c = (x * cosf(axis) + y * sinf(axis)) / d;
                any = c > cosf(angle * 0.5f) + 1e-3f;
            }
        if (any) CHECK(got);
        inside_boxes += any;
        rejected += !got;
    }
    CHECK(inside_boxes > 1000 && rejected > 1000);

    // The default shape is a sphere of the grid's loading range plus the margin;
    // an empty one is dropped.
    ages_space space = {};
    space.right = {1, 0, 0};
    space.forward = {0, 1, 0};
    space.up = {0, 0, 1};
    ages_stream_source s = {};
    s.rotation = {0, 0, 0, 1};
    s.position = {1, 2, 3};
    s.extra_radius = 5;
    SphericalSector out;
    CHECK(shape_to_sector(space, s, nullptr, 100, false, &out));
    CHECK(out.radius == 105.0f && sector_is_sphere(out.angle) && out.center.x == 1.0f);
    ages_stream_shape shape = {};
    shape.local_rotation = {0, 0, 0, 1};
    shape.flags = AGES_STREAM_SHAPE_SECTOR;
    shape.radius = 10;
    shape.sector_angle = 0;
    CHECK(!shape_to_sector(space, s, &shape, 100, false, &out));
    shape.sector_angle = 1;
    shape.flags |= AGES_STREAM_SHAPE_GRID_RANGE;
    shape.range_scale = 0.5f;
    CHECK(shape_to_sector(space, s, &shape, 100, false, &out) && out.radius == 55.0f && out.axis.y > 0.99f);

    printf("AGES-PASS ws-a.2-sector spheres, <=180 and >180 degrees (%u sampled hits, no false negatives)\n",
           inside_boxes);
    return 0;
}
