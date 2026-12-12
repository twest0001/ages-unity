// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Levels of detail: caps hold, no flicker at a boundary, far agents progress.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    Lib lib;
    lib.assets(Lib::block());
    const ages_crowd_world w = lib.world();
    const auto agents = lib.spawn(w, 200, 10);

    ages_crowd_lod_params p;
    CHECK(lib.api->default_lod_params(lib.ctx, &p) == AGES_OK);
    p.distance[1] = p.visible_distance[1] = 10;
    p.distance[2] = p.visible_distance[2] = 25;
    p.distance[3] = p.visible_distance[3] = 40;
    p.max_count[AGES_CROWD_LOD_HIGH] = 5;
    CHECK(lib.api->world_set_lod_params(lib.ctx, w, &p) == AGES_OK);

    ages_crowd_viewer v = {};
    v.position = lib.space.map(0, 2, 0);
    v.forward = lib.space.s.forward;
    v.up = lib.space.s.up;
    v.half_fov_x = v.half_fov_y = 0.6f;

    const auto before = lib.states(w, agents);
    std::vector<uint32_t> changes(agents.size(), 0), lod(agents.size(), 99);
    for (int frame = 0; frame < 300; ++frame) {
        CHECK(lib.api->step(lib.ctx, w, 1.0f / 30.0f, &v, 1) == AGES_OK);
        ages_crowd_world_stats stats = {};
        stats.size = sizeof stats;
        stats.version = AGES_CROWD_WORLD_STATS_VERSION;
        CHECK(lib.api->world_stats(lib.ctx, w, &stats) == AGES_OK);
        CHECK(stats.lod_count[AGES_CROWD_LOD_HIGH] <= 5);
        const auto s = lib.states(w, agents);
        for (size_t i = 0; i < s.size(); ++i) {
            if (frame > 0 && s[i].lod != lod[i]) ++changes[i];
            lod[i] = s[i].lod;
        }
    }
    const auto after = lib.states(w, agents);
    for (size_t i = 0; i < agents.size(); ++i) {
        CHECK(changes[i] < 40);
        if (after[i].lod == AGES_CROWD_LOD_OFF) CHECK(dist(before[i].position, after[i].position) > 0.01f);
    }
    printf("AGES-PASS crowd lod\n");
    return 0;
}
