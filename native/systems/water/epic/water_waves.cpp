// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Water/Source/Runtime/Private/GerstnerWaterWaves.cpp, Engine/Plugins/Experimental/Water/Source/Runtime/Private/GerstnerWaveEvaluation.cpp, Engine/Source/Runtime/Core/Public/Math/RandomStream.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "src/water_core.h"

#include <string.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace water {

namespace {

constexpr double kTwoPiD = 6.28318530717958647692;

// FRandomStream (RandomStream.h): MutateSeed, GetFraction and FRandRange.
struct RandomStream {
    uint32_t seed;

    float fraction()
    {
        seed = seed * 196314165u + 907633515u;
        const uint32_t bits = 0x3F800000u | (seed >> 9);
        float f;
        memcpy(&f, &bits, sizeof(f));
        return f - 1.0f;
    }
    double range(double lo, double hi) { return lo + (hi - lo) * double(fraction()); }
};

float lerp(float a, float b, float t) { return a + (b - a) * t; }
float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// One wave at one point (GerstnerWaveEvaluation::GetWaveOffsetAtPosition).
struct Offset {
    float height;       // Offset.Z
    float offset1d;     // horizontal displacement along the wave direction
    float normal_x, normal_y; // the vertical term is zero upstream ("match the material")
};

Offset offset_at(const Wave& w, float x, float y, float phase_time)
{
    const float position = x * (w.dir_x * w.k) + y * (w.dir_y * w.k) - phase_time;
    float s, c;
    dmath::sincos(position, &s, &c);
    Offset o;
    o.height = c * w.amplitude;
    o.offset1d = -w.q * s;
    o.normal_x = s * w.wka * w.dir_x;
    o.normal_y = s * w.wka * w.dir_y;
    return o;
}

} // namespace

// UGerstnerWaterWaveGeneratorSimple::GenerateGerstnerWaves_Implementation. The
// random calls are made in upstream's order, so a seed gives upstream's waves.
// Lengths are metres here and centimetres there; the lerps are linear in both.
void generate_waves(const ages_water_wave_gen& gen, ages_water_wave* out)
{
    RandomStream random = {uint32_t(gen.seed)};
    const float count = float(gen.num_waves);
    for (uint32_t i = 0; i < gen.num_waves; ++i) {
        const double jitter = random.range(double(gen.randomness * (-1.0f / count)), double(gen.randomness * (1.0f / count)));
        const float alpha = clamp01(float(double(1.0f - float(i) / count) + jitter));

        double angle = double(gen.wind_angle_rad);
        if (i > 0) angle += random.range(-double(gen.direction_spread_rad), double(gen.direction_spread_rad));
        float s, c;
        dmath::sincos(float(__builtin_fmod(angle, kTwoPiD)), &s, &c);

        ages_water_wave& w = out[i];
        w.dir_x = c;
        w.dir_y = s;
        w.wavelength_m = lerp(gen.min_wavelength_m, gen.max_wavelength_m, pow_det(alpha, gen.wavelength_falloff));
        w.amplitude_m = lerp(gen.min_amplitude_m, gen.max_amplitude_m, pow_det(alpha, gen.amplitude_falloff));
        if (w.amplitude_m < 1e-6f) w.amplitude_m = 1e-6f; // 0.0001 cm
        w.steepness = lerp(gen.large_steepness, gen.small_steepness, pow_det(float(i) / count, gen.steepness_falloff));
        w._pad0 = 0;
    }
}

// FGerstnerWave::Recompute. Upstream's gravity is 980 cm/s^2; here it is the
// world's, in host units. Q = Amplitude * (Steepness / WKA) is steepness / k,
// written so that a zero amplitude does not divide by zero.
void prepare_wave(const ages_water_wave& in, float units_per_meter, float gravity, Wave& out)
{
    const float length = dmath::sqrt(in.dir_x * in.dir_x + in.dir_y * in.dir_y);
    out.dir_x = in.dir_x / length;
    out.dir_y = in.dir_y / length;
    out.wavelength = in.wavelength_m * units_per_meter;
    out.amplitude = in.amplitude_m * units_per_meter;
    out.steepness = in.steepness;
    out.k = dmath::kTwoPi / out.wavelength;
    out.omega = dmath::sqrt(out.k * gravity);
    out.wka = out.amplitude * out.k;
    out.q = in.steepness / out.k;
}

// GerstnerWaveEvaluation::GetWaveHeightAtPosition and
// GetSimpleWaveHeightAtPosition. WaveTime is reduced modulo 2 pi in double,
// which changes no sine; BlendWaveBetweenLWCTiles is left out.
float wave_height(const WaveSetView& set, float x, float y, double time, bool simple, float out_normal[3])
{
    float height = 0.0f, sum_x = 0.0f, sum_y = 0.0f;
    for (uint32_t i = 0; i < set.count; ++i) {
        const Wave& w = set.waves[i];
        const float phase_time = float(__builtin_fmod(double(w.omega) * time, kTwoPiD));
        const float position = x * (w.dir_x * w.k) + y * (w.dir_y * w.k) - phase_time;
        if (simple) {
            height += dmath::cos(position) * w.amplitude;
            continue;
        }
        Offset first = offset_at(w, x, y, phase_time);
        if (w.q == 0.0f) {
            sum_x += first.normal_x;
            sum_y += first.normal_y;
            height += first.height;
            continue;
        }
        // Steep waves move points sideways: take a second sample displaced by
        // the largest offset and interpolate back to this position.
        const float mapped = position >= 0.0f
                                 ? __builtin_fmodf(position, dmath::kTwoPi)
                                 : dmath::kTwoPi - __builtin_fabsf(__builtin_fmodf(position, dmath::kTwoPi));
        const bool left = mapped < dmath::kPi;
        const float guess = left ? w.q : -w.q;
        Offset second = offset_at(w, x + w.dir_x * guess, y + w.dir_y * guess, phase_time);
        second.offset1d += guess;
        if (!left) {
            const Offset t = first;
            first = second;
            second = t;
        }
        const float span = second.offset1d - first.offset1d;
        const float alpha = (0.0f - first.offset1d) / (span > 0.0f ? span : 1.0f);
        height += lerp(first.height, second.height, alpha);
        sum_x += lerp(first.normal_x, second.normal_x, alpha);
        sum_y += lerp(first.normal_y, second.normal_y, alpha);
    }
    // SummedNormal.Z = 1 - SummedNormal.Z with a zero sum, then GetSafeNormal.
    const float inv = 1.0f / dmath::sqrt(sum_x * sum_x + sum_y * sum_y + 1.0f);
    out_normal[0] = sum_x * inv;
    out_normal[1] = sum_y * inv;
    out_normal[2] = inv;
    return height;
}

// GerstnerWaveEvaluation::GetWaveAttenuationFactor.
float wave_attenuation(float water_depth, float target_mask_depth)
{
    const float depth = water_depth > 0.0f ? water_depth : 0.0f;
    return clamp01(1.0f - exp_det(-depth / (target_mask_depth / 2.0f)));
}

} // namespace water
} // namespace ages
