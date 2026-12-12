// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/FloatArrayMath.h
//           Engine/Source/Runtime/SignalProcessing/Private/FloatArrayMath.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/BufferVectorOperations.h
//           Engine/Source/Runtime/SignalProcessing/Private/BufferVectorOperations.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Only the functions the graph ops and their DSP classes call are ported.
//  - Scalar C++ only (no ISPC, no VectorRegister). Where the 5.9 vector path
//    computes in a different order than a plain loop (ramp gains, array sum), the
//    4-lane order is reproduced, so results match 5.9 on x86.
//  - TArrayView -> pointer + count; the caller guarantees equal lengths.
#ifndef AGES_AG_EPIC_DSP_ARRAY_MATH_HPP
#define AGES_AG_EPIC_DSP_ARRAY_MATH_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

void array_multiply_by_constant_in_place(float* inout, int32_t num, float gain);
void array_multiply_by_constant(const float* in, int32_t num, float value, float* out);
void array_multiply_in_place(const float* in, float* inout, int32_t num);
void array_multiply(const float* a, const float* b, float* out, int32_t num);
void array_subtract_in_place2(float* inout_minuend, const float* subtrahend, int32_t num);
void array_add_constant_in_place(float* inout, int32_t num, float constant);
void array_fade(float* inout, int32_t num, float start_value, float end_value);
void array_fade(const float* in, int32_t num, float start_value, float end_value, float* out);
void array_mix_in(const float* in, float* to, int32_t num);
void array_mix_in(const float* in, float* to, int32_t num, float gain);
void array_mix_in(const float* in, float* to, int32_t num, float start_gain, float end_gain);
void array_mix_in(const int16_t* in, float* to, int32_t num, float gain);
float array_sum(const float* in, int32_t num);
void array_sum(const float* a, const float* b, float* out, int32_t num);
void array_square(const float* in, float* out, int32_t num);
void array_weighted_sum(const float* a, float gain_a, const float* b, float gain_b, float* out, int32_t num);
void array_weighted_sum(const float* a, float gain_a, const float* b, float* out, int32_t num);
void array_abs(const float* in, float* out, int32_t num);
void array_abs_in_place(float* inout, int32_t num);
void array_sqrt_in_place(float* inout, int32_t num);
void array_multiply_add_in_place(const float* in, float multiplier, float* accumulate, int32_t num);
void array_max(const float* a, const float* b, float* out, int32_t num);
void array_magnitude_to_decibel_in_place(float* inout, int32_t num, float minimum_db);
// channels[ch][frame] <-> interleaved[frame * num_channels + ch]
void array_interleave(const float* const* channels, float* interleaved, int32_t frames, int32_t num_channels);
void array_deinterleave(const float* interleaved, float* const* channels, int32_t frames, int32_t num_channels);
// out[n] = in[2n] + in[2n + 1]
void buffer_sum_2channel_to_mono(const float* in, float* out, int32_t frames);
// All-pass long delay: out_delay = delay * g + in; out = out_delay * -g + delay.
void array_apf_long_delay_process(const float* in, const float* delay, int32_t num, float* out, float* out_delay, float gain);

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
