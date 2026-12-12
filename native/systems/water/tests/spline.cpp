// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Automatic tangents round a circle, and values along a river.
#include "water_test.hpp"

namespace {

void circle()
{
    test::Fixture fx;
    std::vector<ages_water_spline_point> p;
    for (int i = 0; i < 8; ++i) p.push_back(fx.spline_point({10 * cos(i * M_PI / 4), 10 * sin(i * M_PI / 4), 0}, 0, 5));
    const ages_water_body lake = fx.add(fx.body_desc(AGES_WATER_BODY_LAKE, p, {}, AGES_WATER_BODY_AUTO_TANGENTS));
    ages_water_body_info info = {};
    info.size = sizeof(info);
    info.version = AGES_WATER_BODY_INFO_VERSION;
    CHECK(fx.api->body_info(fx.ctx, fx.world, lake, &info) == AGES_OK);
    CHECK_NEAR(info.length, 2 * M_PI * 10, 1.0);
    // Halfway between two points the curve is at radius 9.915; a straight edge
    // would be at 9.24. The polyline keeps within 5 cm of the curve.
    const double c = cos(M_PI / 8), s = sin(M_PI / 8);
    CHECK(fx.query({9.8 * c, 9.8 * s, -1}).flags != 0);
    CHECK(fx.query({10.05 * c, 10.05 * s, -1}).flags == 0);
}

void river_values()
{
    test::Fixture fx;
    const std::vector<ages_water_spline_point> p = {fx.spline_point({0, 0, 0}, 4, 1, 1),
                                                    fx.spline_point({20, 0, 0}, 12, 3, 5)};
    fx.add(fx.body_desc(AGES_WATER_BODY_RIVER, p, {}, AGES_WATER_BODY_AUTO_TANGENTS));
    // Halfway: width 8, depth 2, speed 3.
    CHECK(fx.query({10, 3.9, -0.5}).flags != 0);
    CHECK(fx.query({10, 4.1, -0.5}).flags == 0);
    const ages_water_sample s = fx.query({10, 0, -0.5});
    CHECK_NEAR(s.depth, 2, 1e-3);
    CHECK_NEAR(fx.host.scene(s.velocity.x, s.velocity.y, s.velocity.z).x, 3, 1e-3);
}

} // namespace

int main()
{
    test::section("circle", circle);
    test::section("river width, depth and speed", river_values);
    CHECK(test::g_live == 0);
    return test::done();
}
