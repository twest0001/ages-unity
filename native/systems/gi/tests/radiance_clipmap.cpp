// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The world radiance cache: the indirection table and the probe table agree,
// unused probes are freed, and a full pool is counted.
#include "gi_test.hpp"

namespace {

void check_table(const Frame& f)
{
    std::vector<uint32_t> refs(f.probes.size(), 0);
    for (uint32_t index : f.indirection) {
        if (index == AGES_GI_INVALID_INDEX) continue;
        CHECK(index < f.probes.size());
        if (index < f.probes.size()) ++refs[index];
    }
    for (size_t i = 0; i < f.probes.size(); ++i)
        CHECK(refs[i] == ((f.probes[i].flags & AGES_GI_PROBE_VALID) ? 1u : 0u));
    for (uint32_t index : f.traces) CHECK(index < f.probes.size() && (f.probes[index].flags & AGES_GI_PROBE_VALID));
}

}  // namespace

int main()
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(test::host(), &desc, &ctx);
    ages_gi_scene scene = {};
    CHECK(api.scene_create(ctx, &scene) == AGES_OK);
    add_instance(api, ctx, scene, box_mesh(api, ctx), 0.0f);

    test::section("gi.radiance_table", [&] {
        const ages_gi_settings s = default_settings_of(api, ctx);
        ages_gi_view view = {};
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
        for (int step = 0; step < 40; ++step) check_table(run_frame(api, ctx, view, 3.0 + 1.3 * step));
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
    });

    test::section("gi.radiance_expiry", [&] {
        ages_gi_settings s = default_settings_of(api, ctx);
        s.probe_keep_frames = 3;
        ages_gi_view view = {};
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
        run_frame(api, ctx, view, 3.0);
        // Out of range of every clipmap: everything is dropped at once.
        const Frame far_away = run_frame(api, ctx, view, 1.0e6);
        CHECK(far_away.counts.probe_trace_count == 0);
        check_table(far_away);
        ages_gi_view_stats stats = {};
        stats.size = sizeof(stats);
        stats.version = AGES_GI_FRAME_VERSION;
        CHECK(api.view_stats(ctx, view, &stats) == AGES_OK);
        CHECK(stats.probes_alive == 0);
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
    });

    test::section("gi.radiance_pool_full", [&] {
        ages_gi_settings s = default_settings_of(api, ctx);
        s.max_probes = 4;
        ages_gi_view view = {};
        CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
        check_table(run_frame(api, ctx, view, 3.0));
        ages_gi_view_stats stats = {};
        stats.size = sizeof(stats);
        stats.version = AGES_GI_FRAME_VERSION;
        CHECK(api.view_stats(ctx, view, &stats) == AGES_OK);
        CHECK(stats.probes_alive == 4 && stats.probes_dropped > 0);
        CHECK(api.view_destroy(ctx, view) == AGES_OK);
    });

    desc->shutdown(ctx);
    test::section("gi.radiance_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
