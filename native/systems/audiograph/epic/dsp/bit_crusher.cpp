// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/BitCrusher.h
//           Engine/Source/Runtime/SignalProcessing/Private/BitCrusher.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see bit_crusher.hpp.
#include "epic/dsp/bit_crusher.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

void BitCrusher::init(float in_sample_rate, int32_t channels)
{
    sample_rate = in_sample_rate;
    num_channels = clamp_of(channels, (int32_t)1, kMaxChannels);
    bit_depth = 16.0f;
    bit_delta = 1.0f / amath::pow(2.0f, bit_depth);
    reciprocal_bit_delta = 1.0f / bit_delta;
    phase = 1.0f;
    phase_delta = 1.0f;
    last_output[0] = 0.0f;
    last_output[1] = 0.0f;
}

void BitCrusher::set_sample_rate_crush(float frequency)
{
    phase_delta = clamp_of(frequency, 1.0f, sample_rate) / sample_rate;
}

void BitCrusher::set_bit_depth_crush(float depth)
{
    bit_depth = clamp_of(depth, 1.0f, kMaxBitDepth);
    bit_delta = 1.0f / amath::pow(2.0f, bit_depth);
    reciprocal_bit_delta = 1.0f / bit_delta;
}

void BitCrusher::process_audio(const float* in, int32_t num_samples, float* out)
{
    for (int32_t i = 0; i < num_samples; i += num_channels) {
        phase += phase_delta;
        if (phase >= 1.0f) {
            phase -= 1.0f;
            for (int32_t c = 0; c < num_channels; ++c)
                last_output[c] = bit_delta * floor_of(in[i + c] * reciprocal_bit_delta + 0.5f);
        }
        for (int32_t c = 0; c < num_channels; ++c) out[i + c] = last_output[c];
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
