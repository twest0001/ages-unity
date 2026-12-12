// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// First checks of the gi library: cards of a box, bad input, a few frames of the
// view, and a state round trip. tracks/C-tests.md lists the rest.
#include "gi_test.hpp"

int main()
{
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc && desc->init(test::host(), &ctx) == AGES_OK);
    if (!desc || !ctx) return 1;
    const ages_gi_api& api = *static_cast<const ages_gi_api*>(desc->api);

    ages_gi_card cards[AGES_GI_MAX_CARDS_PER_MESH];
    uint32_t card_count = 0;
    test::section("gi.cards_box", [&] {
        card_count = build_box(api, ctx, cards);
        CHECK(card_count == 6);
        for (uint32_t i = 0; i < card_count && i < 6; ++i) {
            CHECK(cards[i].direction == i);
            CHECK(cards[i].coverage > 0.99f);
        }
    });

    ages_gi_scene scene = {};
    ages_gi_view view = {};
    test::section("gi.frames", [&] {
        CHECK(api.scene_create(ctx, &scene) == AGES_OK);
        const ages_cview cv = {cards, card_count, sizeof(ages_gi_card), 0};
        ages_gi_mesh mesh = {};
        CHECK(api.mesh_register(ctx, &cv, &mesh) == AGES_OK);
        ages_gi_instance_desc d = {};
        d.mesh = mesh;
        d.transform.rot.w = 1.0f;
        d.transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        ages_gi_instance instance = {};
        CHECK(api.instances_create(ctx, scene, &d, 1, &instance) == AGES_OK);
        CHECK(api.mesh_release(ctx, mesh) == AGES_ERR_STATE);

        ages_gi_settings s = {};
        s.size = sizeof(s);
        s.version = AGES_GI_SETTINGS_VERSION;
        CHECK(api.default_settings(ctx, &s) == AGES_OK);
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);

        const Frame first = run_frame(api, ctx, view, 5.0);
        CHECK(first.counts.card_count == 6);
        CHECK(first.counts.capture_count == 6);
        CHECK(first.counts.direct_count == 0);  // nothing captured yet
        CHECK(first.counts.reset_flags == (AGES_GI_RESET_ATLAS | AGES_GI_RESET_PROBES));
        CHECK(first.counts.probe_trace_count > 0);
        for (size_t i = 0; i < first.cards.size(); ++i)
            for (size_t j = i + 1; j < first.cards.size(); ++j) CHECK(!rects_overlap(first.cards[i], first.cards[j]));

        for (const ages_gi_capture_request& r : first.captures) CHECK(r.flags == AGES_GI_CAPTURE_NEW);
        ages_gi_settings used = {};
        used.size = sizeof(used);
        used.version = AGES_GI_SETTINGS_VERSION;
        CHECK(api.view_get_settings(ctx, view, &used) == AGES_OK);
        CHECK(used.atlas_width == 4096);

        const Frame second = run_frame(api, ctx, view, 5.0);
        CHECK(second.counts.capture_count == 6);  // nothing new: the refresh budget re-captures
        for (const ages_gi_capture_request& r : second.captures) CHECK(r.flags == 0);
        CHECK(second.counts.direct_count == 6);
        CHECK(second.counts.reset_flags == 0);
        for (const ages_gi_gpu_card& c : second.cards) CHECK(c.flags & AGES_GI_CARD_CAPTURED);

        // Out of range: every card and, later, every probe goes away.
        const Frame far_away = run_frame(api, ctx, view, 100000.0);
        CHECK(far_away.counts.atlas_texels_used == 0);
        CHECK(far_away.counts.capture_count == 0);
    });

    // More cards than the atlas holds: rectangles never overlap, and a still
    // camera must stop capturing anything new (eviction may not make cards chase
    // each other); only refreshes remain.
    test::section("gi.small_atlas", [&] {
        ages_gi_scene crowd = {};
        CHECK(api.scene_create(ctx, &crowd) == AGES_OK);
        const ages_cview cv = {cards, card_count, sizeof(ages_gi_card), 0};
        ages_gi_mesh mesh = {};
        CHECK(api.mesh_register(ctx, &cv, &mesh) == AGES_OK);
        for (int k = 0; k < 40; ++k) {
            ages_gi_instance_desc d = {};
            d.mesh = mesh;
            d.transform.rot.w = 1.0f;
            d.transform.pos.x = -3.0f * float(k);
            d.transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
            ages_gi_instance instance = {};
            CHECK(api.instances_create(ctx, crowd, &d, 1, &instance) == AGES_OK);
        }
        ages_gi_settings s = {};
        s.size = sizeof(s);
        s.version = AGES_GI_SETTINGS_VERSION;
        CHECK(api.default_settings(ctx, &s) == AGES_OK);
        s.atlas_width = s.atlas_height = 256;
        s.card_max_res = 64;
        ages_gi_view small = {};
        CHECK(api.view_create(ctx, crowd, &s, &small) == AGES_OK);
        Frame f = {};
        for (int frame = 0; frame < 20; ++frame) {
            // Jump the camera once, so near and far cards swap places.
            f = run_frame(api, ctx, small, frame < 8 ? 5.0 : -100.0);
            CHECK(f.counts.atlas_texels_used <= 256u * 256u);
            for (size_t i = 0; i < f.cards.size(); ++i) {
                if (!(f.cards[i].flags & AGES_GI_CARD_VALID)) continue;
                for (size_t j = i + 1; j < f.cards.size(); ++j)
                    if (f.cards[j].flags & AGES_GI_CARD_VALID) CHECK(!rects_overlap(f.cards[i], f.cards[j]));
            }
        }
        for (const ages_gi_capture_request& r : f.captures) CHECK(r.flags == 0);
        CHECK(api.view_destroy(ctx, small) == AGES_OK);
        CHECK(api.scene_destroy(ctx, crowd) == AGES_OK);
        CHECK(api.mesh_release(ctx, mesh) == AGES_OK);
    });

    test::section("gi.state_roundtrip", [&] {
        const test::Bytes a = test::save_state(desc, ctx);
        ages_plugin_ctx* other = nullptr;
        CHECK(desc->init(test::host(), &other) == AGES_OK);
        if (!other) return;
        CHECK(desc->state_load(other, a.data(), a.size()) == AGES_OK);
        CHECK(test::save_state(desc, other) == a);
        test::Random rng(1);
        for (int i = 0; i < 2000; ++i) {
            const test::Bytes bad = test::mutate(a, rng);
            ages_plugin_ctx* c = nullptr;
            if (desc->init(test::host(), &c) != AGES_OK) break;
            desc->state_load(c, bad.data(), bad.size());  // must not crash
            desc->shutdown(c);
        }
        desc->shutdown(other);
    });

    desc->shutdown(ctx);
    test::section("gi.leaks", [&] { CHECK(test::g_live == 0); });
    return test::g_failures ? 1 : 0;
}
