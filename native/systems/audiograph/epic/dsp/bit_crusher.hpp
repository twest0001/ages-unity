// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/BitCrusher.h
//           Engine/Source/Runtime/SignalProcessing/Private/BitCrusher.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct. init also sets the 16-bit step and its reciprocal (5.9 leaves
//    the reciprocal unset until the bit depth is first set).
//  - FMath::Pow -> amath::pow.
#ifndef AGES_AG_EPIC_DSP_BIT_CRUSHER_HPP
#define AGES_AG_EPIC_DSP_BIT_CRUSHER_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

struct BitCrusher {
    static constexpr float kMaxBitDepth = 32.0f;
    static constexpr int32_t kMaxChannels = 2;

    float sample_rate;
    float bit_depth;
    float bit_delta;
    float reciprocal_bit_delta;
    float phase;
    float phase_delta;
    float last_output[kMaxChannels];
    int32_t num_channels;

    void init(float in_sample_rate, int32_t channels);
    void set_sample_rate_crush(float frequency);
    void set_bit_depth_crush(float depth);
    // Interleaved; `out` may equal `in`.
    void process_audio(const float* in, int32_t num_samples, float* out);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
