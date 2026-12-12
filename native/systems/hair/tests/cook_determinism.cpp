// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same curves and settings give the same bytes; the seed changes them.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx(false);
        const test::Bytes again = test::cook_patch(fx.api, fx.ctx);
        CHECK(again == fx.blob);
        ages_hair_groom_info info = {};
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(fx.api->groom_info(fx.ctx, 1u, &info) == AGES_OK);
        CHECK(info.curve_count == test::kStrands);
        CHECK(info.guide_count == test::kStrands); // density 1
        CHECK(info.point_count == test::kStrands * test::kPoints);
        CHECK(info.points_per_guide == test::kPoints);
        CHECK(fabsf(info.max_strand_length - test::kLength) < 1e-3f);
    }
    return test::done("cook_determinism");
}
