// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/InterpolatedOnePole.h
//           Engine/Source/Runtime/SignalProcessing/Private/InterpolatedOnePole.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see interpolated_one_pole.hpp.
#include "epic/dsp/interpolated_one_pole.hpp"

namespace ages {
namespace ag {
namespace dsp {

void InterpolatedLpf::init(float in_sample_rate, int32_t channels)
{
    sample_rate = in_sample_rate;
    num_channels = clamp_of(channels, (int32_t)1, kMaxInterpolatedChannels);
    cutoff_frequency = -1.0f;
    reset();
}

void InterpolatedLpf::start_frequency_interpolation(float target_hz, int32_t interp_length)
{
    curr_interp_length = interp_length;
    if (is_first_change) {
        curr_interp_length = 0;
        is_first_change = 0;
    }
    if (!is_nearly_equal(target_hz, cutoff_frequency)) {
        cutoff_frequency = target_hz;
        const float normalized = clamp_of(2.0f * cutoff_frequency / sample_rate, 0.0f, 1.0f);
        b1_target = amath::exp(-kPi * normalized);
        b1_delta = (curr_interp_length > 1) ? (b1_target - b1_curr) / (float)curr_interp_length : 0.0f;
    }
    if (curr_interp_length <= 1) stop_frequency_interpolation();
}

void InterpolatedLpf::process_audio_frame(const float* in, float* out)
{
    b1_curr += b1_delta;
    for (int32_t c = 0; c < num_channels; ++c) {
        const float x = in[c];
        const float y = x + b1_curr * (z1[c] - x);
        z1[c] = y;
        out[c] = y;
    }
}

void InterpolatedLpf::process_audio_buffer(const float* in, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) {
        const int32_t c = i % num_channels;
        if (c == 0) b1_curr += b1_delta;
        const float x = in[i];
        const float y = x + b1_curr * (z1[c] - x);
        z1[c] = y;
        out[i] = y;
    }
}

void InterpolatedLpf::reset()
{
    b1_curr = 0.0f;
    b1_delta = 0.0f;
    b1_target = b1_curr;
    curr_interp_length = 0;
    clear_memory();
    is_first_change = 1;
}

void InterpolatedLpf::clear_memory()
{
    for (int32_t c = 0; c < kMaxInterpolatedChannels; ++c) z1[c] = 0.0f;
}

void InterpolatedHpf::init(float in_sample_rate, int32_t channels)
{
    sample_rate = in_sample_rate;
    nyquist_limit = 0.5f * sample_rate - 1.0f;
    num_channels = clamp_of(channels, (int32_t)1, kMaxInterpolatedChannels);
    cutoff_frequency = -1.0f;
    a0_target = 0.0f;
    reset();
}

void InterpolatedHpf::start_frequency_interpolation(float target_hz, int32_t interp_length)
{
    curr_interp_length = interp_length;
    if (is_first_change) {
        curr_interp_length = 0;
        is_first_change = 0;
    }
    if (!is_nearly_equal(target_hz, cutoff_frequency)) {
        cutoff_frequency = clamp_of(target_hz, 0.f, nyquist_limit);
        const float g = fast_tan(kPi * cutoff_frequency / sample_rate);
        a0_target = g / (1.0f + g);
        a0_delta = (curr_interp_length > 1) ? (a0_target - a0_curr) / (float)curr_interp_length : 0.0f;
    }
    if (curr_interp_length <= 1) stop_frequency_interpolation();
}

void InterpolatedHpf::process_audio_frame(const float* in, float* out)
{
    a0_curr += a0_delta;
    for (int32_t c = 0; c < num_channels; ++c) {
        const float x = in[c];
        const float vn = (x - z1[c]) * a0_curr;
        const float lpf = vn + z1[c];
        z1[c] = vn + lpf;
        out[c] = x - lpf;
    }
}

void InterpolatedHpf::process_audio_buffer(const float* in, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) {
        const int32_t c = i % num_channels;
        if (c == 0) a0_curr += a0_delta;
        const float x = in[i];
        const float vn = (x - z1[c]) * a0_curr;
        const float lpf = vn + z1[c];
        z1[c] = vn + lpf;
        out[i] = x - lpf;
    }
}

void InterpolatedHpf::reset()
{
    a0_curr = 0.0f;
    a0_delta = 0.0f;
    curr_interp_length = 0;
    clear_memory();
    is_first_change = 1;
}

void InterpolatedHpf::clear_memory()
{
    for (int32_t c = 0; c < kMaxInterpolatedChannels; ++c) z1[c] = 0.0f;
}

} // namespace dsp
} // namespace ag
} // namespace ages
