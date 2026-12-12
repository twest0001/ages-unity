// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/ChannelMap.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - TArray output -> a caller array of kMaxChannelMapGains floats; returns the
//    count written (0 on a bad channel count) instead of a bool.
//  - The Vorbis-order maps are not ported (no decoders here).
#ifndef AGES_AG_EPIC_DSP_CHANNEL_MAP_HPP
#define AGES_AG_EPIC_DSP_CHANNEL_MAP_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kChannelMapMaxNumChannels = 8;
constexpr int32_t kMaxChannelMapGains = kChannelMapMaxNumChannels * kChannelMapMaxNumChannels;

enum class ChannelMapOrder : int32_t { OutputMajorOrder, InputMajorOrder };
enum class MonoUpmixMethod : int32_t { Linear, EqualPower, FullVolume };

struct ChannelMapParams {
    int32_t num_input_channels;
    int32_t num_output_channels;
    ChannelMapOrder order;
    MonoUpmixMethod mono_upmix_method;
    bool is_center_channel_only;
};

// Gains of a num_input x num_output mix matrix, WAVE channel order. Mind the 5.9
// names, which this keeps:
//   OutputMajorOrder: gain[input * num_output + output]
//   InputMajorOrder:  gain[output * num_input + input]
int32_t create_2d_channel_map(const ChannelMapParams& params, float* out_gains);

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
