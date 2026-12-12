// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/MultichannelBuffer.h
//           Engine/Source/Runtime/SignalProcessing/Private/MultichannelBuffer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A multichannel buffer is a view: up to 8 channel pointers and a frame count.
//    The owner carves the samples, so the TArray sizing functions are not needed.
#ifndef AGES_AG_EPIC_DSP_MULTICHANNEL_BUFFER_HPP
#define AGES_AG_EPIC_DSP_MULTICHANNEL_BUFFER_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxChannels = 8;

// FMultichannelBufferView.
struct MultichannelView {
    float* channels[kMaxChannels];
    int32_t num_channels;
    int32_t num_frames;

    // SliceMultichannelBufferView.
    MultichannelView slice(int32_t start_frame, int32_t frames) const
    {
        MultichannelView out = *this;
        for (int32_t c = 0; c < num_channels; ++c) out.channels[c] = channels[c] + start_frame;
        out.num_frames = frames;
        return out;
    }
    // ShiftMultichannelBufferView.
    void shift(int32_t frames)
    {
        const int32_t shifted = clamp_of(frames, 0, num_frames);
        for (int32_t c = 0; c < num_channels; ++c) channels[c] += shifted;
        num_frames -= shifted;
    }
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
