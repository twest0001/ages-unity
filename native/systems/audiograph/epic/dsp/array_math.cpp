// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/FloatArrayMath.cpp
//           Engine/Source/Runtime/SignalProcessing/Private/BufferVectorOperations.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see array_math.hpp.
#include "epic/dsp/array_math.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {
// Frames the 5.9 vector loop would take; the rest is its scalar tail.
inline int32_t simd_frames(int32_t num) { return num & ~3; }
constexpr float kLogE10 = 2.30258509299404568402f;
} // namespace

void array_multiply_by_constant_in_place(float* inout, int32_t num, float gain)
{
    for (int32_t i = 0; i < num; ++i) inout[i] *= gain;
}

void array_multiply_by_constant(const float* in, int32_t num, float value, float* out)
{
    for (int32_t i = 0; i < num; ++i) out[i] = in[i] * value;
}

void array_multiply_in_place(const float* in, float* inout, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) inout[i] = in[i] * inout[i];
}

void array_multiply(const float* a, const float* b, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = a[i] * b[i];
}

void array_subtract_in_place2(float* inout_minuend, const float* subtrahend, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) inout_minuend[i] = inout_minuend[i] - subtrahend[i];
}

void array_add_constant_in_place(float* inout, int32_t num, float constant)
{
    for (int32_t i = 0; i < num; ++i) inout[i] += constant;
}

void array_fade(float* inout, int32_t num, float start_value, float end_value)
{
    array_fade(inout, num, start_value, end_value, inout);
}

void array_fade(const float* in, int32_t num, float start_value, float end_value, float* out)
{
    if (is_nearly_equal(start_value, end_value)) {
        if (start_value == 0.0f) {
            for (int32_t i = 0; i < num; ++i) out[i] = 0.0f;
        } else {
            array_multiply_by_constant(in, num, start_value, out);
        }
        return;
    }
    if (num <= 0) return;
    const int32_t simd = simd_frames(num);
    const float delta = (end_value - start_value) / num;
    // Vector part: gain = lane_index * delta + start.
    for (int32_t i = 0; i < simd; ++i) out[i] = in[i] * ((float)i * delta + start_value);
    // Tail: the gain accumulates.
    float gain = (simd * delta) + start_value;
    for (int32_t i = simd; i < num; ++i) {
        out[i] = in[i] * gain;
        gain += delta;
    }
}

void array_mix_in(const float* in, float* to, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) to[i] += in[i];
}

void array_mix_in(const float* in, float* to, int32_t num, float gain)
{
    for (int32_t i = 0; i < num; ++i) to[i] += in[i] * gain;
}

void array_mix_in(const float* in, float* to, int32_t num, float start_gain, float end_gain)
{
    if (is_nearly_equal(start_gain, end_gain)) {
        if (start_gain != 0.0f) array_mix_in(in, to, num, start_gain);
        return;
    }
    if (num <= 0) return;
    const int32_t simd = simd_frames(num);
    const float delta = (end_gain - start_gain) / num;
    for (int32_t i = 0; i < simd; ++i) to[i] = in[i] * ((float)i * delta + start_gain) + to[i];
    float gain = (simd * delta) + start_gain;
    for (int32_t i = simd; i < num; ++i) {
        to[i] += in[i] * gain;
        gain += delta;
    }
}

void array_mix_in(const int16_t* in, float* to, int32_t num, float gain)
{
    const float conversion = gain / 32767.0f;
    for (int32_t i = 0; i < num; ++i) to[i] += (float)in[i] * conversion;
}

float array_sum(const float* in, int32_t num)
{
    float sum = 0.f;
    const int32_t simd = simd_frames(num);
    if (simd) {
        float lane[4] = {0.f, 0.f, 0.f, 0.f};
        for (int32_t i = 0; i < simd; i += 4) {
            for (int32_t k = 0; k < 4; ++k) lane[k] += in[i + k];
        }
        sum += lane[0] + lane[1] + lane[2] + lane[3];
    }
    for (int32_t i = simd; i < num; ++i) sum += in[i];
    return sum;
}

void array_sum(const float* a, const float* b, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = a[i] + b[i];
}

void array_square(const float* in, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = in[i] * in[i];
}

void array_weighted_sum(const float* a, float gain_a, const float* b, float gain_b, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = (a[i] * gain_a) + (b[i] * gain_b);
}

void array_weighted_sum(const float* a, float gain_a, const float* b, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = (a[i] * gain_a) + b[i];
}

void array_abs(const float* in, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = abs_of(in[i]);
}

void array_abs_in_place(float* inout, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) inout[i] = abs_of(inout[i]);
}

void array_sqrt_in_place(float* inout, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) inout[i] = sqrt_of(inout[i]);
}

void array_multiply_add_in_place(const float* in, float multiplier, float* accumulate, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) accumulate[i] += in[i] * multiplier;
}

void array_max(const float* a, const float* b, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = max_of(a[i], b[i]);
}

void array_magnitude_to_decibel_in_place(float* inout, int32_t num, float minimum_db)
{
    const float scale = 20.f / kLogE10;
    const float minimum = amath::exp(minimum_db * kLogE10 / 20.f);
    const int32_t simd = simd_frames(num);
    for (int32_t i = 0; i < simd; ++i) inout[i] = amath::log(max_of(inout[i], minimum)) * scale;
    for (int32_t i = simd; i < num; ++i) inout[i] = 20.f * amath::log(max_of(inout[i], minimum)) / kLogE10;
}

void array_interleave(const float* const* channels, float* interleaved, int32_t frames, int32_t num_channels)
{
    for (int32_t ch = 0; ch < num_channels; ++ch) {
        const float* in = channels[ch];
        float* out = &interleaved[ch];
        for (int32_t i = 0; i < frames; ++i) {
            *out = in[i];
            out += num_channels;
        }
    }
}

void array_deinterleave(const float* interleaved, float* const* channels, int32_t frames, int32_t num_channels)
{
    for (int32_t ch = 0; ch < num_channels; ++ch) {
        const float* in = &interleaved[ch];
        float* out = channels[ch];
        for (int32_t i = 0; i < frames; ++i) {
            out[i] = *in;
            in += num_channels;
        }
    }
}

void buffer_sum_2channel_to_mono(const float* in, float* out, int32_t frames)
{
    for (int32_t i = 0; i < frames; ++i) out[i] = in[2 * i] + in[2 * i + 1];
}

void array_apf_long_delay_process(const float* in, const float* delay, int32_t num, float* out, float* out_delay, float gain)
{
    for (int32_t i = 0; i < num; ++i) {
        const float delayed = delay[i];
        const float fed = delayed * gain + in[i];
        out_delay[i] = fed;
        out[i] = fed * -gain + delayed;
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
