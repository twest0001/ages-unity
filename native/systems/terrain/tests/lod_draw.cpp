// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// LOD is 0 close up, never falls with distance and stops at the last level; the
// draw list holds every visible subsection once, grouped by LOD.
#include "terrain_test.hpp"

int main()
{
    test::Fixture fx;
    float previous[4] = {}, lod[4] = {};
    for (float distance = 1.0f; distance < 1.0e6f; distance *= 2.0f) {
        const ages_terrain_view_params p = fx.params(15, 15, distance);
        CHECK(fx.api->lod_range(fx.ctx, fx.terrain, &p, 0, 4, lod) == AGES_OK);
        for (int i = 0; i < 4; ++i) {
            CHECK(lod[i] >= previous[i] - 1.0e-4f && lod[i] <= 3.0f);
            previous[i] = lod[i];
        }
        if (distance == 1.0f) CHECK(lod[0] == 0.0f);
    }
    CHECK(lod[0] == 3.0f);

    const float mixed[4] = {2.0f, 0.5f, 3.0f, 0.0f};
    const ages_terrain_view_params p = fx.params(15, 15, 10);
    ages_terrain_draw_instance out[4];
    const ages_view v = test::view_of(out, 4, sizeof(out[0]));
    ages_terrain_draw_list list = {};
    list.size = sizeof(list);
    list.version = AGES_TERRAIN_DRAW_LIST_VERSION;
    CHECK(fx.api->build_draw_list(fx.ctx, fx.terrain, &p, mixed, &v, &list) == AGES_OK);
    CHECK(list.total == 4 && list.visible_components == 4);
    uint32_t seen = 0;
    for (uint32_t l = 0; l < 4; ++l)
        for (uint32_t i = list.first[l]; i < list.first[l] + list.count[l]; ++i) {
            CHECK(out[i].lod == l && uint32_t(mixed[out[i].component]) == l);
            seen |= 1u << out[i].component;
        }
    CHECK(seen == 15u);

    ages_terrain_view_params culled = p;
    culled.frustum_plane_count = 1;
    culled.frustum_planes[0] = 1.0f;      // x >= 1000: everything is outside
    culled.frustum_planes[3] = -1000.0f;
    CHECK(fx.api->build_draw_list(fx.ctx, fx.terrain, &culled, mixed, &v, &list) == AGES_OK);
    CHECK(list.total == 0);
    return 0;
}
