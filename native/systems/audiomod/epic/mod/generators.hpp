// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/Generators/SoundModulationLFO.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/Generators/SoundModulationADEnvelope.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/LFO.h
//           Engine/Source/Runtime/SignalProcessing/Private/LFO.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/Envelope.h
//           Engine/Source/Runtime/SignalProcessing/Private/Envelope.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - POD state stored in the state blob; only the unipolar control-rate paths.
//  - FMath::FRand is a seeded ages::Rng per generator; FastSin is sinf.
//  - The attack curve factor is applied. 5.9's SetAttackCurveFactor clamps the old member instead of the argument, so its factor never changes.
//  - The envelope's sample rate keeps 5.9's truncation to an integer and is capped at 1 MHz.
#ifndef AGES_AM_EPIC_MOD_GENERATORS_HPP
#define AGES_AM_EPIC_MOD_GENERATORS_HPP

#include <math.h>
#include <stdint.h>

#include "ages/ages_audiomod.h"
#include "ages/core/rng.hpp"

namespace ages {
namespace am {

struct GeneratorState {
    float value;
    float phase;
    float loop_count;
    float hold;          /* random sample and hold */
    float env_value;
    float env_start;
    uint32_t rsh_counter;
    int32_t sample_index; /* envelope; -1 = finished */
    uint32_t playing;
    uint32_t _pad0;
    Rng rng;
};
static_assert(sizeof(GeneratorState) == 56, "state layout");

/* Start or restart (also the retrigger of the public API). */
inline void generator_start(GeneratorState& s, const ages_am_generator& g)
{
    s.phase = 0.0f;
    s.loop_count = 0.0f;
    s.hold = 0.0f;
    s.rsh_counter = 0xFFFFFFFFu;
    s.sample_index = 0;
    s.env_start = s.env_value;
    s.playing = 1;
    s._pad0 = 0;
    s.rng.seed((uint64_t(g.seed) << 32) | g.id);
}

inline void generator_init(GeneratorState& s, const ages_am_generator& g)
{
    s.value = g.kind == AGES_AM_GEN_FOLLOWER ? ((g.flags & AGES_AM_GEN_FLAG_INVERT) ? 1.0f : 0.0f) : 1.0f;
    s.env_value = 0.0f;
    generator_start(s, g);
}

inline float lfo_shape(GeneratorState& s, const ages_am_generator& g, float sample_rate)
{
    constexpr float kTwoPiF = 6.28318530717958647692f;
    float offset = g.phase > 0.0f ? fmodf(g.phase, 1.0f) : 0.0f;
    const float p = fmodf(s.phase + offset, 1.0f);
    float out = 0.0f;
    switch (g.shape) {
    case AGES_AM_LFO_SINE: {
        const float wrapped = p > 0.5f ? p - 1.0f : p;
        out = 0.5f * sinf(kTwoPiF * wrapped) + 0.5f;
        break;
    }
    case AGES_AM_LFO_UP_SAW: out = p; break;
    case AGES_AM_LFO_DOWN_SAW: out = 1.0f - p; break;
    case AGES_AM_LFO_SQUARE: out = p > g.pulse_width ? 0.0f : 1.0f; break;
    case AGES_AM_LFO_TRIANGLE: out = 1.0f - fabsf(2.0f * p - 1.0f); break;
    case AGES_AM_LFO_EXPONENTIAL:
        out = powf(p, g.exponential_factor > 1.e-8f ? g.exponential_factor : 1.e-8f);
        break;
    case AGES_AM_LFO_RANDOM_SAMPLE_HOLD: {
        const float threshold = sample_rate / g.frequency;
        const uint32_t limit = threshold < 4.0e9f ? static_cast<uint32_t>(threshold) : 4000000000u;
        if (s.rsh_counter > limit) {
            s.rsh_counter = 0;
            s.hold = s.rng.next_float();
        } else {
            ++s.rsh_counter;
        }
        out = s.hold;
        break;
    }
    default: break;
    }
    return out * g.amplitude;
}

/* One control-rate step. A one-shot LFO holds its last output when done. */
inline void lfo_update(GeneratorState& s, const ages_am_generator& g, double dt)
{
    if (!(dt > 0.0) || !(g.frequency > 0.0f)) return;
    if (s.playing) {
        const float sample_rate = static_cast<float>(1.0 / dt);
        const float increment = g.frequency / sample_rate;
        s.phase -= floorf(s.phase);
        s.value = lfo_shape(s, g, sample_rate) + g.offset;
        s.loop_count += increment;
        s.phase += increment;
        if (!(g.flags & AGES_AM_GEN_FLAG_LOOP) && s.loop_count >= 1.0f) {
            s.playing = 0;
            s.loop_count = 0.0f;
        }
    }
}

/* Keeps attack + decay inside int32. */
inline float clamp_samples(float n) { return n < 1.0e9f ? n : 1.0e9f; }

inline void ad_envelope_update(GeneratorState& s, const ages_am_generator& g, double dt)
{
    if (!(dt > 0.0)) return;
    if (s.sample_index < 0) {
        s.value = 0.0f;
        return;
    }
    const double rate = 1.0 / dt;
    const float sample_rate = static_cast<float>(static_cast<int32_t>(rate < 1.0e6 ? rate : 1.0e6));
    const float attack = clamp_samples(sample_rate * (g.attack_time > 0.0f ? g.attack_time : 0.0f));
    const float decay = clamp_samples(sample_rate * (g.decay_time > 0.0f ? g.decay_time : 0.0f));
    const int32_t attack_count = static_cast<int32_t>(attack);
    const int32_t decay_count = static_cast<int32_t>(decay);
    const float attack_curve = g.attack_curve > 1.e-4f ? g.attack_curve : 1.e-4f;
    const float decay_curve = g.decay_curve > 1.e-4f ? g.decay_curve : 1.e-4f;
    if (s.sample_index < attack_count) {
        const float fraction = static_cast<float>(s.sample_index++) / static_cast<float>(attack_count);
        s.env_value = s.env_start + (1.0f - s.env_start) * powf(fraction, attack_curve);
        s.value = s.env_value;
    } else if (s.sample_index < attack_count + decay_count) {
        const float fraction =
            static_cast<float>(s.sample_index++ - attack_count) / static_cast<float>(decay_count);
        s.env_value = 1.0f - powf(fraction, decay_curve);
        s.value = s.env_value;
    } else if (g.flags & AGES_AM_GEN_FLAG_LOOP) {
        s.sample_index = 0;
    } else {
        s.sample_index = -1;
        s.value = 0.0f;
    }
}

} // namespace am
} // namespace ages

#endif
