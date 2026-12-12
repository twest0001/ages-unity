// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Baked distances against analytic ones, and independence from the range split.
#include "sdf_test.hpp"

using namespace test;

int main()
{
    section("sphere within one voxel in the band", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, sphere(1.0f)));
        add_instance(p, s, instance_desc(m, {0, 0, 0}));
        const float v = voxel(p, s, m);
        for (int i = 0; i < 200; ++i) {
            const float th = 0.1f + 3.0f * float(i) / 200.0f, ph = 0.37f * float(i);
            const float r = 1.0f + (float(i % 9) - 4.0f) * 0.5f * v;
            const ages_vec3 at = {r * sinf(th) * cosf(ph), r * cosf(th), r * sinf(th) * sinf(ph)};
            CHECK(fabsf(distance(p, s, at).distance - (r - 1.0f)) <= v);
        }
        CHECK(distance(p, s, {0.9f, 0, 0}).distance < 0.0f);
    });

    section("box within a voxel and a half, negative inside", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, box(0.5f)));
        add_instance(p, s, instance_desc(m, {0, 0, 0}));
        const float v = voxel(p, s, m);
        for (int i = -3; i <= 3; ++i) {
            const float x = 0.5f + float(i) * 0.5f * v;
            CHECK(fabsf(distance(p, s, {x, 0.1f, -0.15f}).distance - float(i) * 0.5f * v) <= 1.5f * v);
        }
        CHECK(distance(p, s, {0.4f, 0, 0}).distance < 0.0f);
    });

    section("same blob whatever the split", [] {
        Plugin p;
        const Mesh mesh = box(0.5f);
        const std::vector<uint8_t> a = bake(p, mesh), b = bake(p, mesh, 7);
        CHECK(a == b);
    });
    return done();
}
