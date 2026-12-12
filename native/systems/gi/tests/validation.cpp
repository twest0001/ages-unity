// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Stale handles, wrong sizes and versions, short buffers.
#include "gi_test.hpp"

int main()
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(test::host(), &desc, &ctx);
    ages_gi_scene scene = {};
    CHECK(api.scene_create(ctx, &scene) == AGES_OK);
    const ages_gi_mesh mesh = box_mesh(api, ctx);
    const ages_gi_instance instance = add_instance(api, ctx, scene, mesh, 0.0f);
    const ages_gi_settings defaults = default_settings_of(api, ctx);
    ages_gi_view view = {};
    CHECK(api.view_create(ctx, scene, &defaults, &view) == AGES_OK);

    test::section("gi.validation_nulls", [&] {
        CHECK(api.default_settings(ctx, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(api.scene_create(ctx, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(api.mesh_register(ctx, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(api.view_create(ctx, scene, nullptr, &view) == AGES_ERR_INVALID_ARG);
        CHECK(api.view_update(ctx, view, nullptr, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(api.view_write(ctx, view, nullptr) == AGES_ERR_INVALID_ARG);
    });

    test::section("gi.validation_versions", [&] {
        ages_gi_settings s = defaults;
        s.version = 99;
        ages_gi_view other = {};
        CHECK(api.view_create(ctx, scene, &s, &other) == AGES_ERR_VERSION);
        s = defaults;
        s.size = 4;
        CHECK(api.view_set_settings(ctx, view, &s) == AGES_ERR_INVALID_ARG);
        s = defaults;
        s.card_density = -1.0f;
        CHECK(api.view_set_settings(ctx, view, &s) == AGES_ERR_INVALID_ARG);
    });

    test::section("gi.validation_frame", [&] {
        ages_gi_frame_buffers b = {};
        b.size = sizeof(b);
        b.version = AGES_GI_FRAME_VERSION;
        CHECK(api.view_write(ctx, view, &b) == AGES_ERR_STATE);  // nothing planned
        ages_gi_frame_input in = {};
        in.size = sizeof(in);
        in.version = AGES_GI_FRAME_VERSION;
        in.camera_position[1] = __builtin_nan("");
        ages_gi_frame_counts counts = {};
        counts.size = sizeof(counts);
        counts.version = AGES_GI_FRAME_VERSION;
        CHECK(api.view_update(ctx, view, &in, nullptr, &counts) == AGES_ERR_INVALID_ARG);
        in.camera_position[1] = 0.0;
        in.camera_position[0] = 5.0;
        CHECK(api.view_update(ctx, view, &in, nullptr, &counts) == AGES_OK);
        CHECK(api.view_write(ctx, view, &b) == AGES_ERR_BUFFER_TOO_SMALL);
    });

    test::section("gi.validation_stale", [&] {
        CHECK(api.instances_destroy(ctx, &instance, 1) == AGES_OK);
        CHECK(api.instances_destroy(ctx, &instance, 1) == AGES_ERR_INVALID_HANDLE);
        CHECK(api.mesh_release(ctx, mesh) == AGES_OK);
        CHECK(api.mesh_release(ctx, mesh) == AGES_ERR_INVALID_HANDLE);
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
        CHECK(api.view_destroy(ctx, view) == AGES_ERR_INVALID_HANDLE);
        CHECK(api.scene_destroy(ctx, scene) == AGES_OK);
        CHECK(api.scene_destroy(ctx, scene) == AGES_ERR_INVALID_HANDLE);
    });

    desc->shutdown(ctx);
    test::section("gi.validation_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
