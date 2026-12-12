// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Curve segments, extrapolation and automatic tangents through the editor
// helpers, with values worked out by hand.
#include "cine_test.hpp"

using test::key;

namespace {

double eval(test::Fixture& fx, const std::vector<ages_cine_key>& keys, double at, int32_t pre = 0, int32_t post = 0,
            double fallback = 0.0)
{
    ages_cine_channel_desc c = {};
    c.kind = AGES_CINE_CHANNEL_CURVE;
    c.pre_extrap = pre;
    c.post_extrap = post;
    c.default_value = fallback;
    c.key_count = uint32_t(keys.size());
    const ages_cine_time t = {int32_t(floor(at)), float(at - floor(at))};
    double v = 0.0;
    CHECK(fx.api->curve_evaluate(fx.ctx, &c, keys.data(), test::kRate, &t, &v, 1) == AGES_OK);
    return v;
}

} // namespace

int main()
{
    test::section("segments", [] {
        test::Fixture fx;
        CHECK_NEAR(eval(fx, {key(0, 0.0), key(100, 10.0)}, 25), 2.5, 1e-12);
        CHECK_NEAR(eval(fx, {key(0, 3.0, AGES_CINE_INTERP_CONSTANT), key(100, 10.0)}, 99), 3.0, 0.0);
        CHECK_NEAR(eval(fx, {key(0, 3.0, AGES_CINE_INTERP_CONSTANT), key(100, 10.0)}, 100), 10.0, 0.0);
        const std::vector<ages_cine_key> flat = {key(0, 0.0, AGES_CINE_INTERP_CUBIC),
                                                 key(100, 1.0, AGES_CINE_INTERP_CUBIC)};
        CHECK_NEAR(eval(fx, flat, 50), 0.5, 1e-7);
        CHECK_NEAR(eval(fx, flat, 25), 0.15625, 1e-7);
        // Handles of half the span: x(s) = s^3 - 1.5 s^2 + 1.5 s, so s = 0.2 is at
        // tick 24.8, where the value is 3 (1 - s) s^2 + s^3 = 0.104.
        std::vector<ages_cine_key> weighted = flat;
        weighted[0].flags |= AGES_CINE_KEY_WEIGHTED_LEAVE;
        weighted[1].flags |= AGES_CINE_KEY_WEIGHTED_ARRIVE;
        weighted[0].leave_weight = weighted[1].arrive_weight = float((100.0 / 800.0) / 2.0);
        CHECK_NEAR(eval(fx, weighted, 24.8), 0.104, 1e-5);
    });

    test::section("extrapolation", [] {
        test::Fixture fx;
        const std::vector<ages_cine_key> k = {key(100, 1.0), key(200, 3.0)};
        CHECK_NEAR(eval(fx, k, 0, AGES_CINE_EXTRAP_CONSTANT), 1.0, 0.0);
        CHECK_NEAR(eval(fx, k, 0, AGES_CINE_EXTRAP_LINEAR), -1.0, 1e-12);
        CHECK_NEAR(eval(fx, k, 250, 0, AGES_CINE_EXTRAP_CYCLE), 2.0, 1e-6);
        CHECK_NEAR(eval(fx, k, 250, 0, AGES_CINE_EXTRAP_CYCLE_OFFSET), 4.0, 1e-6);
        CHECK_NEAR(eval(fx, k, 50, AGES_CINE_EXTRAP_CYCLE_OFFSET), 0.0, 1e-6);
        CHECK_NEAR(eval(fx, k, 275, 0, AGES_CINE_EXTRAP_OSCILLATE), 1.5, 1e-6);
        CHECK_NEAR(eval(fx, k, 250, 0, AGES_CINE_EXTRAP_NONE, -7.0), -7.0, 0.0);
    });

    test::section("automatic tangents", [] {
        test::Fixture fx;
        const uint32_t smooth = AGES_CINE_INTERP_CUBIC | AGES_CINE_TANGENT_AUTO;
        std::vector<ages_cine_key> k = {key(0, 0.0, smooth), key(100, 1.0, smooth), key(200, 2.0, smooth)};
        CHECK(fx.api->curve_auto_tangents(fx.ctx, k.data(), 3, test::kRate) == AGES_OK);
        CHECK_NEAR(k[1].arrive_tangent, 0.01, 1e-6);
        CHECK_NEAR(k[1].leave_tangent, 0.01, 1e-6);
        CHECK_NEAR(k[0].leave_tangent, 0.0, 0.0);
        CHECK_NEAR(k[2].arrive_tangent, 0.0, 0.0);
        k = {key(0, 0.0, smooth), key(100, 5.0, smooth), key(200, 0.0, smooth)};
        CHECK(fx.api->curve_auto_tangents(fx.ctx, k.data(), 3, test::kRate) == AGES_OK);
        CHECK_NEAR(k[1].leave_tangent, 0.0, 0.0); // flat at a peak
    });

    CHECK(test::g_live == 0);
    return test::done();
}
