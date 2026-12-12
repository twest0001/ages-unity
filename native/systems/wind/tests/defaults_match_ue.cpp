// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Defaults against Unreal Engine 5.9.0 (tag 5.9.0-release). DynamicWind/ means
// Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/. Bend
// budgets are degrees there and radians here; centimetres become metres.
#include "wind_test.hpp"

#define IS(actual_, expected_) CHECK_NEAR(actual_, expected_, 1e-5 * (fabs(double(expected_)) + 1.0))

static const double kDeg = 3.14159265358979323846 / 180.0;

int main()
{
    test::section("class tuning (DynamicWind/DynamicWindSkeletalData.cpp, DynamicWindProvider.cpp)", [] {
        test::Fixture fx;
        ages_wind_tuning t = {};
        t.size = sizeof(t);
        t.version = AGES_WIND_STRUCT_VERSION;
        CHECK(fx.api->default_tuning(fx.ctx, &t) == AGES_OK);
        IS(t.trunk.base_frequency_hz, 4.5);
        IS(t.trunk.tip_frequency_hz, 6.0);
        IS(t.trunk.base_settling_s, 1.2);
        IS(t.trunk.tip_settling_s, 0.6);
        IS(t.trunk.base_max_bend_rad, 0.0);
        IS(t.trunk.tip_max_bend_rad, 90 * kDeg);
        IS(t.trunk.length_frequency_variation, 1.0);
        IS(t.trunk.drag_coefficient, 0.9);
        IS(t.branch.base_frequency_hz, 3.0);
        IS(t.branch.tip_frequency_hz, 4.0);
        IS(t.branch.base_settling_s, 1.2);
        IS(t.branch.tip_settling_s, 0.8);
        IS(t.branch.base_max_bend_rad, 60 * kDeg);
        IS(t.branch.tip_max_bend_rad, 115 * kDeg);
        IS(t.branch.length_frequency_variation, 0.3);
        IS(t.branch.drag_coefficient, 1.2);
        IS(t.trunk_knee_start_m, 6.0);
        IS(t.trunk_knee_end_m, 14.0);
        IS(t.trunk_knee_variation, 0.2);
        IS(t.settling_ramp_exponent, 1.7);
    });
    test::section("wind and force defaults (DynamicWind/)", [] {
        test::Fixture fx(test::kZUpCm);
        const ages_wind_params w = fx.wind();
        IS(w.speed_mps, 5);
        IS(w.amplitude, 1);
        IS(w.min_flutter_hz, 0.5);
        IS(w.max_flutter_hz, 12);
        const ages_wind_force_desc f = fx.force(AGES_WIND_FORCE_RADIAL);
        IS(f.pressure_pa, 100);
        IS(f.radius, 800);  // 8 m in centimetre units
        IS(f.falloff_power, 2);
        IS(f.swirl_core_radius, 100);
        IS(f.propagation_speed_mps, 34);
        ages_wind_capsule_desc c = {};
        c.size = sizeof(c);
        c.version = AGES_WIND_STRUCT_VERSION;
        CHECK(fx.api->default_capsule(fx.ctx, &c) == AGES_OK);
        IS(c.radius, 50);
        IS(c.strength, 1000);
        IS(c.penetration_falloff, 1);
    });
    return test::done();
}
