// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tiles cover a lake exactly once and neighbouring levels differ by at most one.
#include "water_test.hpp"

using test::Vec;

namespace {

struct Rect {
    double f0, f1, r0, r1;
    uint32_t lod;
};

void cover()
{
    test::Fixture fx;
    fx.add_lake(95.9); // 8 x 8 tiles of 24 m, the outer ones nearly full
    ages_water_surface_desc sd = {};
    sd.size = sizeof(sd);
    sd.version = AGES_WATER_SURFACE_DESC_VERSION;
    sd.center = fx.host.pos({0, 0, 0});
    sd.half_extent_forward = sd.half_extent_right = fx.host.len(192);
    sd.tile_size = fx.host.len(24);
    sd.lod_count = 5;
    sd.lod_scale = fx.host.len(48);

    ages_water_select_params sp = {};
    sp.size = sizeof(sp);
    sp.version = AGES_WATER_SELECT_PARAMS_VERSION;
    sp.camera = fx.host.pos({-80, -80, 10});
    uint32_t n = 0;
    CHECK(fx.api->surface_select(fx.ctx, fx.world, &sp, nullptr, 0, &n) == AGES_ERR_STATE);
    CHECK(fx.api->surface_build(fx.ctx, fx.world, &sd) == AGES_OK);
    CHECK(fx.api->surface_select(fx.ctx, fx.world, &sp, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(n > 0);
    std::vector<ages_water_tile> tiles(n);
    uint32_t got = 0;
    CHECK(fx.api->surface_select(fx.ctx, fx.world, &sp, tiles.data(), n, &got) == AGES_OK);
    CHECK(got == n);

    std::vector<Rect> rects;
    for (const ages_water_tile& t : tiles) {
        const Vec c = fx.host.scene(t.center.x, t.center.y, t.center.z);
        rects.push_back({c.x - t.size_forward / 2, c.x + t.size_forward / 2, c.y - t.size_right / 2,
                         c.y + t.size_right / 2, t.lod});
    }
    // Every sample inside the lake is in exactly one tile.
    for (double f = -95; f <= 95; f += 7.3)
        for (double r = -95; r <= 95; r += 7.3) {
            int hits = 0;
            for (const Rect& t : rects) hits += f > t.f0 && f < t.f1 && r > t.r0 && r < t.r1;
            CHECK(hits == 1);
        }
    for (size_t i = 0; i < rects.size(); ++i)
        for (size_t j = i + 1; j < rects.size(); ++j) {
            const Rect &a = rects[i], &b = rects[j];
            const double df = (a.f1 < b.f1 ? a.f1 : b.f1) - (a.f0 > b.f0 ? a.f0 : b.f0);
            const double dr = (a.r1 < b.r1 ? a.r1 : b.r1) - (a.r0 > b.r0 ? a.r0 : b.r0);
            CHECK(!(df > 0.01 && dr > 0.01)); // no overlap
            const bool share_edge = (fabs(df) < 0.01 && dr > 0.01) || (fabs(dr) < 0.01 && df > 0.01);
            if (share_edge) CHECK((a.lod > b.lod ? a.lod - b.lod : b.lod - a.lod) <= 1);
        }

    // Changing a body throws the tree away.
    fx.add_lake(5, {}, 0, 1);
    CHECK(fx.api->surface_select(fx.ctx, fx.world, &sp, tiles.data(), n, &got) == AGES_ERR_STATE);
}

} // namespace

int main()
{
    test::section("tiles cover the water once", cover);
    CHECK(test::g_live == 0);
    return test::done();
}
