// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One wave against the formulas worked by hand, and the generator.
#include "water_test.hpp"

namespace {

constexpr double kLength = 20.0, kAmplitude = 0.5, kGravity = 9.8;

ages_water_waves one_wave(const test::Fixture& fx, float steepness)
{
    ages_water_wave w = {};
    w.dir_x = 1; // forward
    w.wavelength_m = float(kLength);
    w.amplitude_m = float(kAmplitude);
    w.steepness = steepness;
    ages_water_waves set = {};
    CHECK(fx.api->waves_create_explicit(fx.ctx, &w, 1, &set) == AGES_OK);
    return set;
}

void cosine()
{
    test::Fixture fx;
    // Depth 1000: attenuation 1 - exp(-1000 / 10.24) = 1.
    fx.add_lake(200, one_wave(fx, 0), 0, 1000);
    const double k = 2 * M_PI / kLength, omega = sqrt(kGravity * k), quarter = M_PI / 2 / omega;
    CHECK_NEAR(fx.query({0, 0, -5}, 0, AGES_WATER_QUERY_WAVES).wave_height, kAmplitude, 1e-4);
    CHECK_NEAR(fx.query({10, 0, -5}, 0, AGES_WATER_QUERY_WAVES).wave_height, -kAmplitude, 1e-4);
    // A quarter period later the crest is a quarter wavelength further on.
    CHECK_NEAR(fx.query({5, 0, -5}, quarter, AGES_WATER_QUERY_WAVES).wave_height, kAmplitude, 1e-4);
    // Normal (A k sin(kx), 0, 1) normalised, at x = 5.
    const ages_water_sample s = fx.query({5, 0, -5}, 0, AGES_WATER_QUERY_WAVES);
    const test::Vec n = fx.host.scene(s.normal.x, s.normal.y, s.normal.z);
    const double slope = kAmplitude * k, inv = 1 / sqrt(slope * slope + 1);
    CHECK_NEAR(n.x, slope * inv, 1e-4);
    CHECK_NEAR(n.z, inv, 1e-4);
    CHECK_NEAR(s.immersion, 5 + double(s.wave_height), 1e-4);
    // Without the flag the surface is flat.
    CHECK_NEAR(fx.query({0, 0, -5}).wave_height, 0, 0);
}

void steep_crest_and_trough()
{
    test::Fixture fx;
    fx.add_lake(200, one_wave(fx, 1), 0, 1000);
    // Sideways motion sharpens crests but leaves their heights alone.
    CHECK_NEAR(fx.query({0, 0, -5}, 0, AGES_WATER_QUERY_WAVES).wave_height, kAmplitude, 1e-3);
    CHECK_NEAR(fx.query({10, 0, -5}, 0, AGES_WATER_QUERY_WAVES).wave_height, -kAmplitude, 1e-3);
}

void shallow_water()
{
    test::Fixture fx;
    fx.add_lake(200, one_wave(fx, 0), 0, 5);
    // 1 - exp(-5 / (20.48 / 2)) of the crest.
    CHECK_NEAR(fx.query({0, 0, -1}, 0, AGES_WATER_QUERY_WAVES).wave_height, kAmplitude * (1 - exp(-5 / 10.24)), 1e-4);
}

void generator()
{
    test::Fixture fx;
    const ages_water_waves a = fx.generated_waves(16, 11), b = fx.generated_waves(16, 11), c = fx.generated_waves(16, 12);
    ages_water_wave wa[16], wb[16], wc[16];
    uint32_t n = 0;
    CHECK(fx.api->waves_get(fx.ctx, a, wa, 3, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 16);
    CHECK(fx.api->waves_get(fx.ctx, a, wa, 16, &n) == AGES_OK && n == 16);
    CHECK(fx.api->waves_get(fx.ctx, b, wb, 16, &n) == AGES_OK);
    CHECK(fx.api->waves_get(fx.ctx, c, wc, 16, &n) == AGES_OK);
    CHECK(memcmp(wa, wb, sizeof(wa)) == 0);
    CHECK(memcmp(wa, wc, sizeof(wa)) != 0);
    // Wave 0: alpha 1, so the longest and tallest, along the wind, with the
    // large-wave steepness.
    CHECK_NEAR(wa[0].dir_x, 1, 1e-6);
    CHECK_NEAR(wa[0].wavelength_m, 60, 1e-4);
    CHECK_NEAR(wa[0].amplitude_m, 0.8, 1e-5);
    CHECK_NEAR(wa[0].steepness, 0.2, 1e-6);
    // Wave 15: alpha 1/16, both falloffs 2; steepness 0.2 + 0.2 * 15/16.
    CHECK_NEAR(wa[15].wavelength_m, 5.21 + (60 - 5.21) / 256, 1e-3);
    CHECK_NEAR(wa[15].amplitude_m, 0.04 + 0.76 / 256, 1e-5);
    CHECK_NEAR(wa[15].steepness, 0.3875, 1e-5);
}

} // namespace

int main()
{
    test::section("one wave", cosine);
    test::section("steep wave", steep_crest_and_trough);
    test::section("shallow water", shallow_water);
    test::section("generator", generator);
    CHECK(test::g_live == 0);
    return test::done();
}
