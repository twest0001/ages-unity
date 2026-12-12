// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/ChannelMap.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see channel_map.hpp.
//  - The 7.1 matrix is the 5.9 PLATFORM_MICROSOFT one (identity, WAVE order) on
//    every platform, so every platform mixes the same way.
//  - Every path lists gains as [input][output]; ChannelMapOrder::InputMajorOrder
//    transposes them to [output][input], exactly as 5.9 does.
//  - MonoUpmix* constants from AudioMixerCore/Public/AudioDefines.h.
#include "epic/dsp/channel_map.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

constexpr float kMonoUpmixFullVolume = 1.0f;
constexpr float kMonoUpmixEqualPower = 0.707f;
constexpr float kMonoUpmixLinear = 0.5f;

// [number of outputs - 1][output * 8 + input]
constexpr float kOutputChannelMaps[kChannelMapMaxNumChannels][kMaxChannelMapGains] = {
    { // ToMonoMatrix
        0.707f, 0.707f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f,
    },
    { // ToStereoMatrix
        1.0f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f,
        0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.707f, 0.0f, 0.707f,
    },
    { // ToTriMatrix
        1.0f, 0.0f, 0.0f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.707f, 0.0f, 0.707f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    },
    { // ToQuadMatrix
        1.0f, 0.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f,
    },
    { // To5Matrix
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f,
    },
    { // To5Point1Matrix
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f,
    },
    { // ToHexMatrix
        1.0f, 0.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
    },
    { // To7Point1Matrix
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
    },
};

int32_t generic_input_map(int32_t num_in, int32_t num_out, float* out)
{
    const float* matrix = kOutputChannelMaps[num_out - 1];
    int32_t n = 0;
    for (int32_t input = 0; input < num_in; ++input) {
        for (int32_t output = 0; output < num_out; ++output) out[n++] = matrix[output * kChannelMapMaxNumChannels + input];
    }
    return n;
}

int32_t mono_input_map(int32_t num_out, MonoUpmixMethod method, bool center_only, float* out)
{
    int32_t n = 0;
    if (num_out == 1) {
        out[n++] = 1.0f;
    } else if ((num_out == 3 || num_out > 4) && center_only) {
        for (int32_t output = 0; output < num_out; ++output) out[n++] = (output == 2) ? 1.0f : 0.0f;
    } else {
        const float gain = method == MonoUpmixMethod::Linear ? kMonoUpmixLinear
                         : method == MonoUpmixMethod::EqualPower ? kMonoUpmixEqualPower : kMonoUpmixFullVolume;
        out[n++] = gain;
        out[n++] = gain;
        const float* matrix = kOutputChannelMaps[num_out - 1];
        for (int32_t output = 2; output < num_out; ++output) out[n++] = matrix[output * kChannelMapMaxNumChannels];
    }
    return n;
}

int32_t quad_input_map(int32_t num_out, float* out)
{
    // Front left, front right, surround left, surround right of the 8-wide matrix.
    constexpr int32_t kInputs[4] = {0, 1, 4, 5};
    const float* matrix = kOutputChannelMaps[num_out - 1];
    int32_t n = 0;
    for (int32_t i = 0; i < 4; ++i) {
        for (int32_t output = 0; output < num_out; ++output) out[n++] = matrix[output * kChannelMapMaxNumChannels + kInputs[i]];
    }
    return n;
}

void transpose_order(int32_t num_in, int32_t num_out, float* map)
{
    float copy[kMaxChannelMapGains];
    for (int32_t i = 0; i < num_in * num_out; ++i) copy[i] = map[i];
    for (int32_t input = 0; input < num_in; ++input) {
        int32_t original = input * num_out;
        int32_t target = input;
        for (int32_t output = 0; output < num_out; ++output) {
            map[target] = copy[original];
            original++;
            target += num_in;
        }
    }
}

} // namespace

int32_t create_2d_channel_map(const ChannelMapParams& params, float* out_gains)
{
    const int32_t num_in = params.num_input_channels;
    const int32_t num_out = params.num_output_channels;
    if (num_in <= 0 || num_in > kChannelMapMaxNumChannels || num_out <= 0 || num_out > kChannelMapMaxNumChannels) return 0;

    int32_t n;
    if (num_in == 1) n = mono_input_map(num_out, params.mono_upmix_method, params.is_center_channel_only, out_gains);
    else if (num_in == 4) n = quad_input_map(num_out, out_gains);
    else n = generic_input_map(num_in, num_out, out_gains);

    if (params.order == ChannelMapOrder::InputMajorOrder) transpose_order(num_in, num_out, out_gains);
    return n;
}

} // namespace dsp
} // namespace ag
} // namespace ages
