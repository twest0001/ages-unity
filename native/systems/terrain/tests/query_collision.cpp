// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Samples, rays and exported collision describe the same triangles, split from
// (0,0) to (1,1); holes are missed by rays and marked in the materials.
#include <math.h>

#include "terrain_test.hpp"

int main()
{
    for (int z_up = 0; z_up < 2; ++z_up) {
        test::Fixture fx(z_up != 0);
        std::vector<float> collision(4 * 16 * 16);
        std::vector<uint8_t> materials(4 * 15 * 15);
        const ages_view hv = test::view_of(collision.data(), collision.size(), 4);
        const ages_view mv = test::view_of(materials.data(), materials.size(), 1);
        CHECK(fx.api->collision_range(fx.ctx, fx.terrain, 0, 0, 4, &hv, &mv) == AGES_OK);
        CHECK(materials[0] == 0);

        const float x = 3.75f, y = 5.25f; // triangle (00, 11, 10) of cell (3, 5)
        const float h00 = collision[5 * 16 + 3], h10 = collision[5 * 16 + 4], h11 = collision[6 * 16 + 4];
        const float expected = h00 + (h10 - h00) * 0.75f + (h11 - h10) * 0.25f;

        const ages_vec3 point = fx.point(x, y, 100);
        ages_terrain_sample s;
        CHECK(fx.api->sample_range(fx.ctx, fx.terrain, &point, 0, 1, &s) == AGES_OK);
        CHECK(s.flags == AGES_TERRAIN_SAMPLE_INSIDE && s.layer == 0);
        CHECK(fabsf(fx.up_of(s.position) - expected) < 1.0e-4f);
        CHECK(fx.up_of(s.normal) > 0.5f);

        ages_terrain_ray ray = {};
        ray.origin = point;
        ray.direction = fx.point(0, 0, -1);
        ray.max_distance = 200;
        ages_terrain_hit hit;
        CHECK(fx.api->raycast_range(fx.ctx, fx.terrain, &ray, 0, 1, &hit) == AGES_OK);
        CHECK(hit.flags == AGES_TERRAIN_HIT && fabsf(hit.distance - (100.0f - expected)) < 1.0e-3f);

        ages_terrain_brush hole = fx.brush(AGES_TERRAIN_BRUSH_HOLE, x, y, 2.0f, 1.0f);
        ages_terrain_dirty dirty;
        CHECK(fx.api->edit_apply(fx.ctx, fx.terrain, &hole, &dirty) == AGES_OK);
        CHECK(dirty.flags == AGES_TERRAIN_DIRTY_VISIBILITY);
        CHECK(fx.api->raycast_range(fx.ctx, fx.terrain, &ray, 0, 1, &hit) == AGES_OK);
        CHECK(hit.flags == 0);
        CHECK(fx.api->collision_range(fx.ctx, fx.terrain, 0, 0, 4, &hv, &mv) == AGES_OK);
        CHECK(materials[5 * 15 + 3] == AGES_TERRAIN_HOLE_MATERIAL);
    }
    return 0;
}
