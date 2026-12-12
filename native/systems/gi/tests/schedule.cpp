// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Capture budgets, the camera-cut boost and the lighting budget.
#include "gi_test.hpp"

int main()
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(test::host(), &desc, &ctx);
    ages_gi_scene scene = {};
    CHECK(api.scene_create(ctx, &scene) == AGES_OK);
    const ages_gi_mesh mesh = box_mesh(api, ctx);
    add_instance(api, ctx, scene, mesh, 0.0f);

    test::section("gi.schedule_captures", [&] {
        ages_gi_settings s = default_settings_of(api, ctx);
        s.captures_per_frame = 2;
        ages_gi_view view = {};
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
        const uint32_t expected[4] = {2, 2, 2, 1};  // then one refresh a frame
        for (uint32_t frame = 0; frame < 4; ++frame)
            CHECK(run_frame(api, ctx, view, 5.0).counts.capture_count == expected[frame]);
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
    });

    test::section("gi.schedule_lighting", [&] {
        ages_gi_settings s = default_settings_of(api, ctx);
        s.direct_texels_per_frame = 1;  // one card a frame at least
        ages_gi_view view = {};
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
        run_frame(api, ctx, view, 5.0);
        std::vector<uint32_t> seen;
        for (uint32_t frame = 0; frame < 6; ++frame) {
            const Frame f = run_frame(api, ctx, view, 5.0);
            CHECK(f.counts.direct_count == 1);
            if (f.direct.size() == 1) seen.push_back(f.direct[0]);
        }
        // Never-lit cards come first, so six frames light six different cards.
        for (size_t i = 0; i < seen.size(); ++i)
            for (size_t j = i + 1; j < seen.size(); ++j) CHECK(seen[i] != seen[j]);
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
    });

    desc->shutdown(ctx);
    test::section("gi.schedule_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
