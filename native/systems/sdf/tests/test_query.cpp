// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Gradient, nearest instance, rays and sphere casts.
#include "sdf_test.hpp"

using namespace test;

int main()
{
    section("nearest instance and outward gradient", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, sphere(0.5f)));
        const ages_sdf_instance left = add_instance(p, s, instance_desc(m, {-2, 0, 0}));
        const ages_sdf_instance right = add_instance(p, s, instance_desc(m, {2, 0, 0}));
        const ages_sdf_distance_result a = distance(p, s, {-1.4f, 0, 0});
        const ages_sdf_distance_result b = distance(p, s, {1.4f, 0, 0});
        CHECK(a.instance.id == left.id);
        CHECK(b.instance.id == right.id);
        CHECK(a.gradient[0] > 0.9f);
        CHECK(b.gradient[0] < -0.9f);
        CHECK(distance(p, s, {0, 50, 0}, 1.0f).instance.id == 0);
    });

    section("ray and sphere cast", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, sphere(0.5f)));
        const ages_sdf_instance i = add_instance(p, s, instance_desc(m, {0, 0, 5}));
        const float v = voxel(p, s, m);
        ages_sdf_ray rays[3] = {};
        for (ages_sdf_ray& r : rays) {
            r.max_t = 20.0f;
            r.direction[2] = 1.0f;
        }
        rays[1].radius = 0.25f;
        rays[2].origin[1] = 3.0f;  // passes by
        ages_sdf_ray_hit hits[3] = {};
        CHECK(p.api->query_rays(p.ctx, s, rays, hits, 0, 3) == AGES_OK);
        CHECK(hits[0].hit == 1 && hits[0].instance.id == i.id && fabsf(hits[0].t - 4.5f) <= 2.0f * v);
        CHECK(hits[1].hit == 1 && fabsf(hits[1].t - 4.25f) <= 2.0f * v);
        CHECK(hits[2].hit == 0 && hits[2].t == 20.0f);
        CHECK(hits[0].normal[2] < -0.9f);
    });

    section("a destroyed instance is gone at once", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, box(0.5f)));
        const ages_sdf_instance i = add_instance(p, s, instance_desc(m, {0, 0, 0}));
        CHECK(p.api->mesh_release(p.ctx, m) == AGES_ERR_STATE);
        CHECK(p.api->instances_destroy(p.ctx, s, &i, 1) == AGES_OK);
        CHECK(distance(p, s, {0.6f, 0, 0}).instance.id == 0);
        CHECK(p.api->mesh_release(p.ctx, m) == AGES_OK);
    });
    return done();
}
