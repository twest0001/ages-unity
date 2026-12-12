// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged state blobs are rejected or load cleanly (run under ASan/UBSan).
#include "gi_test.hpp"

int main()
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(test::host(), &desc, &ctx);
    ages_gi_scene scene = {};
    CHECK(api.scene_create(ctx, &scene) == AGES_OK);
    const ages_gi_mesh mesh = box_mesh(api, ctx);
    for (int i = 0; i < 4; ++i) add_instance(api, ctx, scene, mesh, 2.0f * float(i));
    const ages_gi_settings s = default_settings_of(api, ctx);
    ages_gi_view view = {};
    CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
    run_frame(api, ctx, view, 5.0);

    test::section("gi.fuzz_state", [&] {
        const test::Bytes blob = test::save_state(desc, ctx);
        test::g_quiet = true;
        test::Random rng(11);
        ages_plugin_ctx* other = nullptr;
        CHECK(desc->init(test::host(), &other) == AGES_OK);
        if (!other) return;
        for (int i = 0; i < 100000; ++i) {
            test::Bytes bad = test::mutate(blob, rng);
            if (rng.below(2)) test::reseal(bad);  // half get past the checksum
            if (desc->state_load(other, bad.data(), bad.size()) != AGES_OK) continue;
            desc->shutdown(other);
            CHECK(desc->init(test::host(), &other) == AGES_OK);
        }
        desc->shutdown(other);
        test::g_quiet = false;
    });

    desc->shutdown(ctx);
    test::section("gi.fuzz_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
