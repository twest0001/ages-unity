// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DynamicDelayAPF.h
//           Engine/Source/Runtime/SignalProcessing/Private/DynamicDelayAPF.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/LinearInterpFractionalDelay.h
//           Engine/Source/Runtime/SignalProcessing/Private/LinearInterpFractionalDelay.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct; the integer delay line is a RingBuffer and the scratch
//    buffers are carved from the op state at init.
//  - FLinearInterpFractionalDelay is folded in as a sample history; same
//    interpolation, four samples at a time over the history unrolled into scratch.
//  - The minimum delay is at least 2 samples (5.9 asserts that the internal block
//    size is positive).
//  - The history is unrolled and written back in runs, without a modulo per sample.
#ifndef AGES_AG_EPIC_DSP_DYNAMIC_DELAY_APF_HPP
#define AGES_AG_EPIC_DSP_DYNAMIC_DELAY_APF_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/ring_buffer.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct DynamicDelayApf {
    LinearEase g;
    float ease_time_sec;
    int32_t min_delay;
    int32_t max_delay;
    int32_t num_delay_samples;
    int32_t num_internal_samples;
    int32_t max_fractional_delay;
    int32_t history_position;
    RingBuffer integer_line;
    Rel<float> history;
    Rel<float> work_a;
    Rel<float> work_b;
    Rel<float> line_input;
    Rel<float> linear; // scratch: the history unrolled, then the block

    void init(Carver& carver, float in_g, int32_t in_min_delay, int32_t in_max_delay, int32_t max_internal_samples,
              float sample_rate);
    void set_g(float in_g) { g.set_value(in_g, ease_time_sec); }
    void set_ease_time_sec(float seconds) { ease_time_sec = seconds; }
    void reset(void* base); // clears the delay lines; G keeps its value
    void state_holes(StateHoles* out) const; // free ring slots and scratch
    // delays[i] is the delay in samples for in[i]. `out` may equal `in`.
    void process_audio(void* base, const float* in, const float* delays, float* out, int32_t num);

private:
    void process_block(void* base, const float* in, const float* delays, int32_t num, float* out);
    void fractional_delay(void* base, const float* in, const float* delays, int32_t num, float* out);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
