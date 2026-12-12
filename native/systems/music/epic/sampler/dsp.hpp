// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixDsp/Private/HarmonixDsp/Modulators/{Adsr,Lfo}.cpp
//           and Effects/BiquadFilter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Envelope, LFO and biquad. Changes: curves are a quadratic bend instead of
// curve tables; time in frames; no libm.
#ifndef AGES_MUSIC_EPIC_DSP_HPP
#define AGES_MUSIC_EPIC_DSP_HPP

#include <stdint.h>

#include "ages/ages_music.h"
#include "ages/core/dmath.hpp"

namespace ages {
namespace mus {

// 2^x for x in [-60, 60] (clamped), by a series on the fraction.
inline float exp2_approx(float x)
{
    if (!(x > -60.0f)) x = -60.0f;
    if (x > 60.0f) x = 60.0f;
    int32_t whole = (int32_t)x;
    if ((float)whole > x) --whole;
    const float f = (x - (float)whole) * 0.69314718f;
    float r = 1.0f +
              f * (1.0f + f * (0.5f + f * (1.0f / 6 + f * (1.0f / 24 + f * (1.0f / 120 + f * (1.0f / 720))))));
    float scale = 1.0f;
    for (int32_t i = 0; i < whole; ++i) scale *= 2.0f;
    for (int32_t i = 0; i > whole; --i) scale *= 0.5f;
    return r * scale;
}
inline float db_to_linear(float db) { return exp2_approx(db * 0.16609640f); }

// Bend a 0..1 ramp: curve 0 is linear, positive starts slower, negative faster.
inline float bend_curve(float t, float curve) { return t + curve * (t * t - t); }

constexpr int32_t kEnvAttack = 0, kEnvDecay = 1, kEnvSustain = 2, kEnvRelease = 3, kEnvDone = 4;

struct Envelope {
    int32_t stage;
    uint32_t age;        // frames in this stage
    float level;
    float release_from;

    void start() { stage = kEnvAttack, age = 0, level = 0.0f, release_from = 0.0f; }
    void release()
    {
        if (stage >= kEnvRelease) return;
        stage = kEnvRelease;
        age = 0;
        release_from = level;
    }
    // Advance `frames` and return the level.
    float advance(const ages_mus_adsr& s, float sample_rate, uint32_t frames)
    {
        age += frames;
        if (stage == kEnvAttack) {
            const float length = s.attack * sample_rate;
            if ((float)age < length) return level = bend_curve((float)age / length, s.attack_curve);
            level = 1.0f;
            stage = kEnvDecay;
            age = 0;
            return level;
        }
        if (stage == kEnvDecay) {
            const float length = s.decay * sample_rate;
            if ((float)age < length)
                return level = s.sustain + (1.0f - s.sustain) * bend_curve(1.0f - (float)age / length, s.decay_curve);
            stage = kEnvSustain;
        }
        if (stage == kEnvSustain) return level = s.sustain;
        if (stage == kEnvRelease) {
            const float length = s.release * sample_rate;
            if ((float)age < length)
                return level = release_from * bend_curve(1.0f - (float)age / length, s.release_curve);
            stage = kEnvDone;
        }
        return level = 0.0f;
    }
};

// The wave at `phase` in [0, 1), 0..1. `cycle` seeds RANDOM (held for a cycle).
inline float lfo_wave(int32_t wave, float phase, uint32_t cycle)
{
    switch (wave) {
    case AGES_MUS_WAVE_SINE: return 0.5f + 0.5f * dmath::sin((phase + 0.75f) * dmath::kTwoPi);
    case AGES_MUS_WAVE_SQUARE: return phase < 0.5f ? 1.0f : 0.0f;
    case AGES_MUS_WAVE_SAW_UP: return phase;
    case AGES_MUS_WAVE_SAW_DOWN: return 1.0f - phase;
    case AGES_MUS_WAVE_TRIANGLE: return phase < 0.5f ? 2.0f * phase : 2.0f - 2.0f * phase;
    case AGES_MUS_WAVE_RANDOM: return (float)((cycle * 2654435761u) >> 16) / 65535.0f;
    default: return 0.0f;
    }
}

struct Biquad {
    float b0, b1, b2, a1, a2;

    // type is AGES_MUS_FILTER_*; false (leave unfiltered) for OFF and unknown.
    bool design(int32_t type, float freq, float q, float gain_db, float sample_rate)
    {
        if (type < AGES_MUS_FILTER_LOWPASS || type > AGES_MUS_FILTER_HIGHSHELF) return false;
        if (!(freq > 10.0f)) freq = 10.0f;
        if (freq > 0.49f * sample_rate) freq = 0.49f * sample_rate;
        if (!(q > 0.05f)) q = 0.05f;
        const float w = dmath::kTwoPi * freq / sample_rate;
        const float c = dmath::cos(w), s = dmath::sin(w);
        float alpha = s / (2.0f * q), a0;
        const float a = db_to_linear(gain_db * 0.5f);
        switch (type) {
        case AGES_MUS_FILTER_LOWPASS:
        case AGES_MUS_FILTER_HIGHPASS: {
            const float t = type == AGES_MUS_FILTER_LOWPASS ? 1.0f - c : 1.0f + c;
            a0 = 1.0f + alpha;
            b0 = b2 = 0.5f * t;
            b1 = type == AGES_MUS_FILTER_LOWPASS ? t : -t;
            a1 = -2.0f * c;
            a2 = 1.0f - alpha;
            break;
        }
        case AGES_MUS_FILTER_BANDPASS:
            a0 = 1.0f + alpha;
            b0 = alpha, b1 = 0.0f, b2 = -alpha;
            a1 = -2.0f * c;
            a2 = 1.0f - alpha;
            break;
        case AGES_MUS_FILTER_PEAK:
            a0 = 1.0f + alpha / a;
            b0 = 1.0f + alpha * a, b1 = -2.0f * c, b2 = 1.0f - alpha * a;
            a1 = -2.0f * c;
            a2 = 1.0f - alpha / a;
            break;
        default: { // shelves
            float z = (a + 1.0f / a) * (1.0f / q - 1.0f) + 2.0f;
            if (z < 0.001f) z = 0.001f;
            alpha = s * 0.5f * dmath::sqrt(z);
            const float k = 2.0f * dmath::sqrt(a) * alpha;
            const float sign = type == AGES_MUS_FILTER_LOWSHELF ? 1.0f : -1.0f;
            const float cs = sign * c;
            a0 = (a + 1.0f) + (a - 1.0f) * cs + k;
            b0 = a * ((a + 1.0f) - (a - 1.0f) * cs + k);
            b1 = sign * 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cs);
            b2 = a * ((a + 1.0f) - (a - 1.0f) * cs - k);
            a1 = sign * -2.0f * ((a - 1.0f) + (a + 1.0f) * cs);
            a2 = (a + 1.0f) + (a - 1.0f) * cs - k;
            break;
        }
        }
        const float n = 1.0f / a0;
        b0 *= n, b1 *= n, b2 *= n, a1 *= n, a2 *= n;
        return true;
    }

    // Transposed direct form II.
    float process(float x, float& z1, float& z2) const
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_EPIC_DSP_HPP
