// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad handles, sizes and numbers are refused without harm.
#include "sdf_test.hpp"

using namespace test;

int main()
{
    section("handles and arguments", [] {
        Plugin p;
        const ages_sdf_scene stale = scene(p);
        CHECK(p.api->scene_destroy(p.ctx, stale) == AGES_OK);
        CHECK(p.api->scene_destroy(p.ctx, stale) == AGES_ERR_INVALID_HANDLE);
        CHECK(p.api->scene_commit(p.ctx, stale) == AGES_ERR_INVALID_HANDLE);
        CHECK(p.api->scene_commit(p.ctx, ages_sdf_scene{0}) == AGES_ERR_INVALID_HANDLE);

        const ages_sdf_scene s = scene(p);
        ages_sdf_instance out = {};
        const ages_sdf_instance_desc d = instance_desc(ages_sdf_mesh{12345}, {0, 0, 0});
        CHECK(p.api->instances_create(p.ctx, s, &d, 1, &out) == AGES_ERR_INVALID_ARG);
        CHECK(p.api->instances_create(p.ctx, s, nullptr, 1, &out) == AGES_ERR_INVALID_ARG);
        const ages_vec3 at = {0, 0, 0};
        ages_sdf_distance_result r = {};
        CHECK(p.api->query_distance(p.ctx, s, &at, NAN, &r, 0, 1) == AGES_ERR_INVALID_ARG);
        CHECK(p.api->query_distance(p.ctx, s, &at, -1.0f, &r, 0, 1) == AGES_ERR_INVALID_ARG);
    });

    section("bake input", [] {
        Plugin p;
        const ages_sdf_bake_settings s = settings(p);
        ages_sdf_bake b = {};
        Mesh bad = box(0.5f);
        bad.indices[3] = 99;
        ages_sdf_mesh_input in = input(bad);
        CHECK(p.api->bake_begin(p.ctx, &in, &s, &b) == AGES_ERR_INVALID_ARG);
        bad = box(0.5f);
        bad.positions[2].y = NAN;
        in = input(bad);
        CHECK(p.api->bake_begin(p.ctx, &in, &s, &b) == AGES_ERR_INVALID_ARG);
        const Mesh good = box(0.5f);
        in = input(good);
        CHECK(p.api->bake_begin(p.ctx, &in, &s, &b) == AGES_OK);
        uint64_t size = 0;
        CHECK(p.api->bake_finish(p.ctx, b, &size) == AGES_SDF_ERR_INCOMPLETE);
        CHECK(p.api->bake_run(p.ctx, b, 0xFFFFFFFFu, 2) == AGES_ERR_INVALID_ARG);
        CHECK(p.api->bake_destroy(p.ctx, b) == AGES_OK);
        CHECK(p.api->bake_destroy(p.ctx, b) == AGES_ERR_INVALID_HANDLE);
    });
    return done();
}
