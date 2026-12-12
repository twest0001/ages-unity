// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/GrainDelay.h
//           Engine/Source/Runtime/SignalProcessing/Private/GrainDelay.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct; the grain pool and the free and active lists are fixed arrays
//    for 100 grains (5.9's own limit). Lines are carved at init.
//  - No Reset: a reset rebuilds the whole state.
//  - FMath::Pow -> amath::pow.
#ifndef AGES_AG_EPIC_DSP_GRAIN_DELAY_HPP
#define AGES_AG_EPIC_DSP_GRAIN_DELAY_HPP

#include <stdint.h>

#include "epic/dsp/delay.hpp"
#include "epic/dsp/dynamics_processor.hpp"
#include "epic/dsp/grain_envelope.hpp"
#include "epic/dsp/tap_delay_pitch_shifter.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct GrainDelay {
    static constexpr int32_t kEnvelopeSampleCount = 1024;
    static constexpr float kMaxAbsPitchShiftInOctaves = 6.0f;
    static constexpr int32_t kMaxGrainCapacity = 100;

    struct Grain {
        TapDelayPitchShifter pitch_shifter;
        float delay_tap_position_msec;
        float num_frames_rendered;
        float duration_frames;
        float pitch_shift_ratio_offset;
    };

    Delay line;
    DynamicsProcessor dynamics;
    Grain grains[kMaxGrainCapacity];
    int32_t free_grains[kMaxGrainCapacity];
    int32_t active_grains[kMaxGrainCapacity];
    float envelope[kEnvelopeSampleCount];
    int32_t num_grains; // slots handed out so far
    int32_t num_free;
    int32_t num_active;
    GrainEnvelopeType envelope_type;
    float feedback_amount;
    float last_frame;
    int32_t max_grains;
    float sample_rate;
    float pitch_shift_ratio_base;
    float max_delay_seconds;

    void init(Carver& carver, float in_sample_rate, float in_max_delay_seconds = 2.0f);

    float clamp_delay_msec(float msec) const { return clamp_of(msec, 0.0f, 1000.0f * max_delay_seconds); }
    float clamp_duration_msec(float msec) const { return clamp_of(msec, 0.0f, 1000.0f * max_delay_seconds); }
    static float clamp_delay_ratio(float ratio) { return clamp_of(ratio, -1.0f, 1.0f); }
    static float clamp_pitch_shift(float semitones)
    {
        return clamp_of(semitones, -12.0f * kMaxAbsPitchShiftInOctaves, 12.0f * kMaxAbsPitchShiftInOctaves);
    }
    static float pitch_shift_frame_ratio(float semitones) { return amath::pow(2.0f, semitones / 12.0f); }

    void set_max_grains(int32_t count) { max_grains = clamp_of(count, (int32_t)1, kMaxGrainCapacity); }
    void set_envelope(GrainEnvelopeType type);
    void set_feedback_amount(float amount) { feedback_amount = clamp_of(amount, 0.0f, 0.95f); }
    void set_base_pitch_shift_ratio(float ratio);
    void spawn_grain(float delay_msec, float duration_msec, float pitch_ratio_offset);
    // Frames start_frame .. end_frame, both included. `out` may equal `in`.
    void synthesize_audio(void* base, int32_t start_frame, int32_t end_frame, const float* in, float* out);

private:
    void apply_pitch_ratio(Grain& grain) const;
    float synthesize_frame(void* base);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
