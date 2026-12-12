// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Each force basis and an event envelope, read through `sample`.
#include "wind_test.hpp"

namespace {

const double kRho = 1.225;

// The velocity a single force adds at a point.
test::Vec added(test::Fixture& fx, const ages_wind_force_desc& desc, test::Vec at)
{
    const ages_vec3 p = fx.host.point(at);
    ages_wind_sample before = {}, after = {};
    REQUIRE_OK(fx.api->sample(fx.ctx, fx.world, &p, &before, 1));
    ages_wind_force f = {};
    REQUIRE_OK(fx.api->force_create(fx.ctx, fx.world, &desc, &f));
    REQUIRE_OK(fx.api->sample(fx.ctx, fx.world, &p, &after, 1));
    REQUIRE_OK(fx.api->force_destroy(fx.ctx, fx.world, f));
    return fx.host.scene({after.velocity_mps.x - before.velocity_mps.x, after.velocity_mps.y - before.velocity_mps.y,
                          after.velocity_mps.z - before.velocity_mps.z});
}

}  // namespace

int main()
{
    test::section("radial: pressure falls off with (1 - d/r)^power", [] {
        test::Fixture fx;
        const test::Vec v = added(fx, fx.force(AGES_WIND_FORCE_RADIAL), {0, 4, 0});
        CHECK_NEAR(v.y, sqrt(2 * 100 * 0.25 / kRho), 1e-3);
        CHECK_NEAR(v.x, 0.0, 1e-4);
    });
    test::section("directional: the same everywhere", [] {
        test::Fixture fx;
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_DIRECTIONAL);
        d.direction = fx.host.dir({0, 1, 0});
        CHECK_NEAR(added(fx, d, {500, 3, 2}).y, sqrt(2 * 100 / kRho), 1e-3);
    });
    test::section("swirl: tangential, weighted by core / radius", [] {
        test::Fixture fx;
        const test::Vec v = added(fx, fx.force(AGES_WIND_FORCE_SWIRL), {4, 0, 0});
        const double speed = sqrt(2 * 100 * 0.25 * 0.25 / kRho);
        CHECK_NEAR(sqrt(v.x * v.x + v.y * v.y), speed, 1e-3);
        CHECK_NEAR(v.x, 0.0, 1e-3);
    });
    test::section("cone: nothing behind it", [] {
        test::Fixture fx;
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_CONE);
        d.direction = fx.host.dir({1, 0, 0});
        CHECK(added(fx, d, {4, 0, 0}).x > 1.0);
        CHECK_NEAR(added(fx, d, {-4, 0, 0}).x, 0.0, 1e-5);
    });
    test::section("a pulse arrives late by distance / speed", [] {
        test::Fixture fx;
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_RADIAL);
        d.flags |= AGES_WIND_FORCE_EVENT_ONLY;
        ages_wind_force f = {};
        REQUIRE_OK(fx.api->force_create(fx.ctx, fx.world, &d, &f));
        ages_wind_event_desc e = {};
        e.size = sizeof(e);
        e.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(fx.api->default_event(fx.ctx, AGES_WIND_EVENT_PULSE, &e));
        e.duration_s = 1.0f;
        REQUIRE_OK(fx.api->force_emit_event(fx.ctx, fx.world, f, &e));
        fx.run(30);
        const ages_vec3 p = fx.host.point({0, 4, 0});
        ages_wind_sample s = {};
        REQUIRE_OK(fx.api->sample(fx.ctx, fx.world, &p, &s, 1));
        const double age = 0.5 - 4.0 / 34.0;
        const double pressure = 100 * sin(3.14159265358979 * age) * 0.25;
        CHECK_NEAR(fx.host.scene(s.velocity_mps).y, sqrt(2 * pressure / kRho), 0.05);
    });
    return test::done();
}
