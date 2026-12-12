// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A brush changes only the rectangle it reports; region write restores bytes;
// painting keeps the blended weights summing to 255.
#include "terrain_test.hpp"

int main()
{
    test::Fixture fx;
    const std::vector<uint16_t> before = fx.read_heights();
    ages_terrain_brush b = fx.brush(AGES_TERRAIN_BRUSH_RAISE, 10, 12, 4, 2);
    ages_terrain_dirty d;
    CHECK(fx.api->edit_apply(fx.ctx, fx.terrain, &b, &d) == AGES_OK);
    CHECK(d.flags == AGES_TERRAIN_DIRTY_HEIGHTS && d.content_version == 1);
    const std::vector<uint16_t> after = fx.read_heights();
    CHECK(after[12 * test::kSide + 10] == before[12 * test::kSide + 10] + 128);
    for (uint32_t y = 0; y < test::kSide; ++y)
        for (uint32_t x = 0; x < test::kSide; ++x)
            if (x < d.x0 || x >= d.x1 || y < d.y0 || y >= d.y1)
                CHECK(after[y * test::kSide + x] == before[y * test::kSide + x]);

    const ages_terrain_rect all = {0, 0, test::kSide, test::kSide};
    const ages_cview data = test::cview_of(before.data(), before.size(), 2);
    CHECK(fx.api->region_write(fx.ctx, fx.terrain, AGES_TERRAIN_REGION_HEIGHTS, 0, &all, &data, &d) == AGES_OK);
    CHECK(fx.read_heights() == before);

    b = fx.brush(AGES_TERRAIN_BRUSH_PAINT, 8, 8, 5, 0.5f);
    b.layer = 1;
    CHECK(fx.api->edit_apply(fx.ctx, fx.terrain, &b, &d) == AGES_OK);
    std::vector<uint8_t> w0(test::kSamples), w1(test::kSamples);
    const ages_view v0 = test::view_of(w0.data(), w0.size(), 1), v1 = test::view_of(w1.data(), w1.size(), 1);
    CHECK(fx.api->region_read(fx.ctx, fx.terrain, AGES_TERRAIN_REGION_WEIGHTS, 0, &all, &v0) == AGES_OK);
    CHECK(fx.api->region_read(fx.ctx, fx.terrain, AGES_TERRAIN_REGION_WEIGHTS, 1, &all, &v1) == AGES_OK);
    CHECK(w1[8 * test::kSide + 8] > 100);
    for (uint32_t i = 0; i < test::kSamples; ++i) CHECK(w0[i] + w1[i] == 255);

    CHECK(fx.api->revert(fx.ctx, fx.terrain, &d) == AGES_OK);
    CHECK(fx.read_heights() == before);
    return 0;
}
