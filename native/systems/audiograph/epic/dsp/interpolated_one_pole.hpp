// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/InterpolatedOnePole.h
//           Engine/Source/Runtime/SignalProcessing/Private/InterpolatedOnePole.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain structs; Z1 is fixed at 8 channels.
//  - Scalar code only: one coefficient step per frame for any channel count.
//    (The 5.9 vector path for exactly two channels steps its stored coefficient
//    once too often per buffer; mono and four channels match it.)
//  - FMath::Exp -> amath::exp.
//  - ArrayCalculateResponseInPlace is not ported.
#ifndef AGES_AG_EPIC_DSP_INTERPOLATED_ONE_POLE_HPP
#define AGES_AG_EPIC_DSP_INTERPOLATED_ONE_POLE_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxInterpolatedChannels = 8;

struct InterpolatedLpf {
    float cutoff_frequency;
    float b1_curr;
    float b1_delta;
    float b1_target;
    float z1[kMaxInterpolatedChannels];
    int32_t curr_interp_length;
    float sample_rate;
    int32_t num_channels;
    int32_t is_first_change;

    void init(float in_sample_rate, int32_t channels);
    // Call once per block with the block length, process that many frames, then
    // call stop_frequency_interpolation().
    void start_frequency_interpolation(float target_hz, int32_t interp_length = 1);
    void stop_frequency_interpolation()
    {
        b1_delta = 0.0f;
        b1_curr = b1_target;
    }
    void process_audio_frame(const float* in, float* out);
    // `num` counts samples (interleaved); `out` may equal `in`.
    void process_audio_buffer(const float* in, float* out, int32_t num);
    void reset();
    void clear_memory();
};

struct InterpolatedHpf {
    float cutoff_frequency;
    float a0_curr;
    float a0_delta;
    float a0_target;
    float z1[kMaxInterpolatedChannels];
    int32_t curr_interp_length;
    float sample_rate;
    float nyquist_limit;
    int32_t num_channels;
    int32_t is_first_change;

    void init(float in_sample_rate, int32_t channels);
    void start_frequency_interpolation(float target_hz, int32_t interp_length = 1);
    void stop_frequency_interpolation()
    {
        a0_delta = 0.0f;
        a0_curr = a0_target;
    }
    void process_audio_frame(const float* in, float* out);
    void process_audio_buffer(const float* in, float* out, int32_t num);
    void reset();
    void clear_memory();
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
