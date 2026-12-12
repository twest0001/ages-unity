// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/MultichannelLinearResampler.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A plain struct; WorkBuffer is a Rel<float> carved at init with the capacity
//    of the input ring buffers (the most one call can need).
//  - FMultichannelCircularBuffer -> an array of RingBuffer; the output is a
//    MultichannelView.
//  - ensure/check on bad ratios -> the ratio is ignored.
#ifndef AGES_AG_EPIC_DSP_LINEAR_RESAMPLER_HPP
#define AGES_AG_EPIC_DSP_LINEAR_RESAMPLER_HPP

#include <stdint.h>

#include "epic/dsp/multichannel_buffer.hpp"
#include "epic/dsp/ring_buffer.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct LinearResampler {
    static constexpr float kMaxFrameRatio = 100.f;
    static constexpr float kMinFrameRatio = 0.001f;
    static constexpr float kMinFrameRatioFrameDelta = 0.001f;

    Rel<float> work;
    float current_input_frame_index;
    float current_frame_ratio;
    float target_frame_ratio;
    float frame_ratio_frame_delta;
    int32_t num_frames_to_interpolate;
    int32_t num_channels;

    static uint64_t state_bytes(uint32_t input_capacity) { return (uint64_t)input_capacity * sizeof(float) + 16; }
    void init(Carver& carver, int32_t channels, uint32_t input_capacity);
    // Back to the 5.9 constructor's state (the work buffer keeps its size).
    void reset();

    void set_frame_ratio(float ratio, int32_t desired_frames_to_interpolate = 0);
    float map_input_frame_to_output_frame(float input_index) const;
    float map_output_frame_to_input_frame(float output_index) const;
    int32_t num_input_frames_needed(int32_t num_output_frames) const;
    // Consumes from `in[0..num_channels)` and writes out.num_frames frames, fewer
    // if the input runs short. Returns the frames written.
    int32_t process_and_consume_audio(void* base, RingBuffer* in, const MultichannelView& out);

private:
    float process_channel(const float* in, int32_t num_in, float* out, int32_t num_out) const;
    static int32_t num_buffer_frames(int32_t num_output_frames);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
