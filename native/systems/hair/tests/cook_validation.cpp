// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Unusable curves and settings are refused.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx(false);
        ages_vec3 positions[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
        uint32_t offsets[3] = {0u, 2u, 4u};
        ages_hair_groom_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_HAIR_COOK_VERSION;
        d.point_count = 4u;
        d.curve_count = 2u;
        d.positions = positions;
        d.curve_offsets = offsets;
        ages_hair_cook_settings s = {};
        s.size = sizeof(s);
        s.version = AGES_HAIR_COOK_VERSION;
        CHECK(fx.api->default_cook_settings(fx.ctx, &s) == AGES_OK);
        test::Bytes out;
        const ages_writer w = {&out, test::write_bytes};
        CHECK(fx.api->groom_cook(fx.ctx, &d, &s, &w) == AGES_OK);

        offsets[1] = 1u; // a one-point curve
        CHECK(fx.api->groom_cook(fx.ctx, &d, &s, &w) == AGES_HAIR_ERR_BAD_CURVES);
        offsets[1] = 2u;
        positions[2].y = NAN;
        CHECK(fx.api->groom_cook(fx.ctx, &d, &s, &w) == AGES_HAIR_ERR_BAD_CURVES);
        positions[2].y = 1.0f;
        s.points_per_guide = 5u;
        CHECK(fx.api->groom_cook(fx.ctx, &d, &s, &w) == AGES_ERR_INVALID_ARG);
    }
    return test::done("cook_validation");
}
