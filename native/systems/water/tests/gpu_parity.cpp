// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The wave sum the surface shader evaluates (AgesWaterGerstner.hlsl, written out here
// in C++ line for line) against the CPU query: the drawn surface and the surface the
// boats float on must be the same one.
#include "water_test.hpp"

namespace {

struct Out {
    double x, y, height, nx, ny, nz;
};

double saturate(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// Mirrors AgesWaterGerstnerSum: x forward, y right, positions in metres.
Out shader_sum(const ages_water_gpu_wave* w, uint32_t count, double x, double y, double time, double attenuation)
{
    const double two_pi = 2 * M_PI;
    Out o = {x, y, 0, 0, 0, 0};
    for (uint32_t i = 0; i < count; ++i) {
        const double k = two_pi / w[i].wavelength;
        const double phase_time = fmod(double(w[i].angular_speed) * time, two_pi);
        const double pos = (x * w[i].dir_x + y * w[i].dir_y) * k - phase_time;
        const double s = sin(pos), c = cos(pos);
        const double wka = w[i].amplitude * k;
        const double q = w[i].steepness / k;
        o.x += -q * s * w[i].dir_x * attenuation;
        o.y += -q * s * w[i].dir_y * attenuation;
        o.height += c * w[i].amplitude * attenuation;
        o.nx += s * wka * w[i].dir_x * attenuation;
        o.ny += s * wka * w[i].dir_y * attenuation;
        o.nz += c * w[i].steepness * saturate(w[i].amplitude * 50.0 / w[i].wavelength) * attenuation;
    }
    return o;
}

std::vector<ages_water_gpu_wave> gpu_waves(const test::Fixture& fx, uint32_t* count)
{
    uint32_t bodies = 0, waves = 0;
    CHECK(fx.api->gpu_data(fx.ctx, fx.world, nullptr, 0, &bodies, nullptr, 0, &waves) == AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<ages_water_gpu_body> b(bodies);
    std::vector<ages_water_gpu_wave> w(waves);
    CHECK(fx.api->gpu_data(fx.ctx, fx.world, b.data(), bodies, &bodies, w.data(), waves, &waves) == AGES_OK);
    CHECK(bodies == 1 && b[0].wave_count == waves && b[0].wave_first == 0);
    *count = waves;
    return w;
}

void flat_waves_match_exactly()
{
    test::Fixture fx;
    ages_water_wave w[3] = {};
    w[0].dir_x = 1; w[0].wavelength_m = 20; w[0].amplitude_m = 0.4f;
    w[1].dir_x = 0.6f; w[1].dir_y = 0.8f; w[1].wavelength_m = 7; w[1].amplitude_m = 0.15f;
    w[2].dir_y = -1; w[2].wavelength_m = 3; w[2].amplitude_m = 0.05f;
    ages_water_waves set = {};
    CHECK(fx.api->waves_create_explicit(fx.ctx, w, 3, &set) == AGES_OK);
    fx.add_lake(300, set, 0, 1000);
    uint32_t n = 0;
    const std::vector<ages_water_gpu_wave> g = gpu_waves(fx, &n);
    for (double t = 0; t < 40; t += 13.7)
        for (double x = -30; x < 30; x += 7.1)
            for (double y = -30; y < 30; y += 9.3) {
                const Out s = shader_sum(g.data(), n, x, y, t, 1.0);
                const ages_water_sample q = fx.query({x, y, -3}, t, AGES_WATER_QUERY_WAVES);
                CHECK_NEAR(q.wave_height, s.height, 2e-4);
                CHECK_NEAR(s.x, x, 1e-9);
            }
}

void steep_waves_follow_the_cpu_surface()
{
    test::Fixture fx;
    // One wave: the CPU undoes a wave's own horizontal motion, so a single wave is exact up to
    // its one interpolation step. (With several waves upstream undoes each wave's motion
    // separately, which differs from the true sum the shader draws by design.)
    ages_water_wave w[1] = {};
    w[0].dir_x = 0.8f; w[0].dir_y = 0.6f; w[0].wavelength_m = 14; w[0].amplitude_m = 0.7f; w[0].steepness = 0.5f;
    ages_water_waves set = {};
    CHECK(fx.api->waves_create_explicit(fx.ctx, w, 1, &set) == AGES_OK);
    fx.add_lake(300, set, 0, 1000);
    uint32_t n = 0;
    const std::vector<ages_water_gpu_wave> g = gpu_waves(fx, &n);
    double worst = 0, amplitude = 0;
    for (uint32_t i = 0; i < n; ++i) amplitude += g[i].amplitude;
    for (double t = 0; t < 30; t += 9.1)
        for (double x = -40; x < 40; x += 5.3)
            for (double y = -40; y < 40; y += 6.7) {
                // The point the shader moves the grid vertex (x, y) to, and the height there.
                const Out s = shader_sum(g.data(), n, x, y, t, 1.0);
                const ages_water_sample q = fx.query({s.x, s.y, -3}, t, AGES_WATER_QUERY_WAVES);
                const double d = fabs(double(q.wave_height) - s.height);
                if (d > worst) worst = d;
            }
    // One interpolation step, so the two agree to a few percent of the amplitude, not bit for bit.
    CHECK(worst < 0.04 * amplitude);
}

void attenuation_is_applied_to_everything()
{
    test::Fixture fx;
    fx.add_lake(300, fx.generated_waves(6, 2), 0, 5);
    uint32_t n = 0;
    const std::vector<ages_water_gpu_wave> g = gpu_waves(fx, &n);
    const double attenuation = 1 - exp(-5 / (20.48 / 2));
    const Out s = shader_sum(g.data(), n, 3, 4, 1.0, attenuation);
    const Out full = shader_sum(g.data(), n, 3, 4, 1.0, 1.0);
    CHECK_NEAR(s.height, full.height * attenuation, 1e-9);
    const ages_water_sample q = fx.query({3, 4, -1}, 1.0, AGES_WATER_QUERY_WAVES | AGES_WATER_QUERY_SIMPLE_WAVES);
    // Simple waves are cosine heights only: they match the shader sum with no steepness.
    double simple = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const double k = 2 * M_PI / g[i].wavelength;
        simple += cos((3 * g[i].dir_x + 4 * g[i].dir_y) * k - fmod(double(g[i].angular_speed) * 1.0, 2 * M_PI)) * g[i].amplitude;
    }
    CHECK_NEAR(q.wave_height, simple * attenuation, 3e-4);
}

void layout_matches_the_shader()
{
    test::Fixture fx;
    int64_t layout = 0;
    CHECK(fx.desc->query(fx.ctx, "gpu_layout", &layout) == AGES_OK);
    CHECK((layout & 0xffff) == 32); // AgesWaterWave in the shader: 8 floats
    CHECK((layout >> 16) == 32);    // AgesWaterBody: 8 words
}

} // namespace

int main()
{
    test::section("flat waves match the CPU", flat_waves_match_exactly);
    test::section("steep waves follow the CPU surface", steep_waves_follow_the_cpu_surface);
    test::section("depth attenuation", attenuation_is_applied_to_everything);
    test::section("gpu buffer layout", layout_matches_the_shader);
    CHECK(test::g_live == 0);
    return test::done();
}
