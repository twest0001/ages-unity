// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/TapDelayPitchShifter.h
//           Engine/Source/Runtime/SignalProcessing/Private/TapDelayPitchShifter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct; the delay line is a ported Delay passed with its state base.
//  - FMath::Cos -> amath::cos; Fmod and Wrap written with floorf.
#ifndef AGES_AG_EPIC_DSP_TAP_DELAY_PITCH_SHIFTER_HPP
#define AGES_AG_EPIC_DSP_TAP_DELAY_PITCH_SHIFTER_HPP

#include <stdint.h>

#include "epic/dsp/delay.hpp"
#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct TapDelayPitchShifter {
    static constexpr float kMinDelayLength = 10.0f;
    static constexpr float kMaxDelayLength = 100.0f;
    static constexpr float kMaxAbsPitchShiftInOctaves = 6.0f;

    static float clamp_pitch_shift(float semitones)
    {
        return clamp_of(semitones, -12.0f * kMaxAbsPitchShiftInOctaves, 12.0f * kMaxAbsPitchShiftInOctaves);
    }
    static float clamp_delay_length(float msec) { return clamp_of(msec, kMinDelayLength, kMaxDelayLength); }

    ExponentialEase current_delay_length;
    float sample_rate;
    float current_target_delay_length;
    float current_pitch_shift;
    float current_pitch_shift_ratio;
    float phasor_phase;
    float phasor_phase_increment;

    void init(float in_sample_rate, float pitch_shift, float delay_length);
    void set_delay_length(float msec);
    void set_pitch_shift(float semitones);
    void set_pitch_shift_ratio(float ratio);
    float read_doppler_shifted_tap(const Delay& delay, const void* base, float read_offset_msec = 0.0f);
    // Reads, then writes the input, sample by sample. `out` may equal `in`.
    void process_audio(Delay& delay, void* base, const float* in, int32_t num_frames, float* out);

private:
    void update_phasor_increment();
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
