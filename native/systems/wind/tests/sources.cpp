// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Source weighting and point falloff, read through `sample`.
#include "wind_test.hpp"

namespace {

test::Vec sample(test::Fixture& fx, test::Vec at)
{
    const ages_vec3 p = fx.host.point(at);
    ages_wind_sample s = {};
    REQUIRE_OK(fx.api->sample(fx.ctx, fx.world, &p, &s, 1));
    return fx.host.scene(s.velocity_mps);
}

ages_wind_source_desc source(test::Fixture& fx, uint32_t type, float speed, float strength, test::Vec direction)
{
    ages_wind_source_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WIND_STRUCT_VERSION;
    REQUIRE_OK(fx.api->default_source(fx.ctx, type, &d));
    d.speed_mps = speed;
    d.strength = strength;
    d.direction = fx.host.dir(direction);
    return d;
}

}  // namespace

int main()
{
    test::section("global wind alone", [] {
        test::Fixture fx;
        const test::Vec v = sample(fx, {0, 0, 1});
        CHECK_NEAR(v.x, 5.0, 1e-4);
        CHECK_NEAR(v.y, 0.0, 1e-4);
        CHECK_NEAR(v.z, 0.0, 1e-4);
    });
    test::section("directional sources average by weight and add to the global wind", [] {
        test::Fixture fx;
        ages_wind_source a = {}, b = {};
        const ages_wind_source_desc da = source(fx, AGES_WIND_SOURCE_DIRECTIONAL, 4, 1, {0, 1, 0});
        const ages_wind_source_desc db = source(fx, AGES_WIND_SOURCE_DIRECTIONAL, 8, 3, {0, 1, 0});
        REQUIRE_OK(fx.api->source_create(fx.ctx, fx.world, &da, &a));
        REQUIRE_OK(fx.api->source_create(fx.ctx, fx.world, &db, &b));
        const test::Vec v = sample(fx, {0, 0, 1});
        CHECK_NEAR(v.x, 5.0, 1e-4);
        CHECK_NEAR(v.y, 7.0, 1e-4);
    });
    test::section("a point source falls off with 1 - (d/r)^2 and ends at its radius", [] {
        test::Fixture fx;
        ages_wind_source_desc d = source(fx, AGES_WIND_SOURCE_POINT, 10, 1, {1, 0, 0});
        d.radius = 10.0f / fx.host.space.meters_per_unit;
        ages_wind_source s = {};
        REQUIRE_OK(fx.api->source_create(fx.ctx, fx.world, &d, &s));
        const test::Vec near_ = sample(fx, {0, 5, 0});
        CHECK_NEAR(near_.x, 5.0, 1e-4);
        CHECK_NEAR(near_.y, 10.0 * 0.75, 1e-4);
        const test::Vec outside = sample(fx, {0, 11, 0});
        CHECK_NEAR(outside.y, 0.0, 1e-5);
    });
    return test::done();
}
