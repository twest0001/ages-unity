// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/MultichannelLinearResampler.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see linear_resampler.hpp.
#include "epic/dsp/linear_resampler.hpp"

namespace ages {
namespace ag {
namespace dsp {

void LinearResampler::init(Carver& carver, int32_t channels, uint32_t input_capacity)
{
    work = carver.take<float>(input_capacity);
    num_channels = clamp_of(channels, 0, kMaxChannels);
    reset();
}

void LinearResampler::reset()
{
    current_input_frame_index = 0.f;
    current_frame_ratio = 1.f;
    target_frame_ratio = 1.f;
    frame_ratio_frame_delta = 0.f;
    num_frames_to_interpolate = 0;
}

void LinearResampler::set_frame_ratio(float ratio, int32_t desired)
{
    if (!((ratio >= kMinFrameRatio) && (ratio <= kMaxFrameRatio))) return;

    if ((desired <= 1) || is_nearly_equal(ratio, current_frame_ratio)) {
        current_frame_ratio = ratio;
        target_frame_ratio = ratio;
        frame_ratio_frame_delta = 0.f;
        num_frames_to_interpolate = 0;
    } else {
        target_frame_ratio = ratio;
        num_frames_to_interpolate = desired;
        frame_ratio_frame_delta = (target_frame_ratio - current_frame_ratio) / (num_frames_to_interpolate);
        while ((num_frames_to_interpolate > 1) && (abs_of(frame_ratio_frame_delta) < kMinFrameRatioFrameDelta)) {
            num_frames_to_interpolate /= 2;
            if (num_frames_to_interpolate > 0) {
                frame_ratio_frame_delta = (target_frame_ratio - current_frame_ratio) / (num_frames_to_interpolate);
            }
        }
    }
}

float LinearResampler::map_output_frame_to_input_frame(float output_index) const
{
    float input_index = 0.f;
    if (num_frames_to_interpolate > 0) {
        if (output_index < num_frames_to_interpolate) {
            const float deltas = frame_ratio_frame_delta * (output_index * (output_index + 1.f) / 2.f);
            input_index = output_index * current_frame_ratio + deltas;
        } else {
            const float deltas = frame_ratio_frame_delta * (num_frames_to_interpolate * (num_frames_to_interpolate + 1.f) / 2.f);
            input_index = num_frames_to_interpolate * current_frame_ratio + deltas
                        + (output_index - num_frames_to_interpolate) * target_frame_ratio;
        }
    } else {
        input_index = target_frame_ratio * output_index;
    }
    return input_index + current_input_frame_index;
}

float LinearResampler::map_input_frame_to_output_frame(float input_index) const
{
    float output_index = 0.f;
    if (num_frames_to_interpolate > 0) {
        const float deltas = (num_frames_to_interpolate * (num_frames_to_interpolate + 1.f) / 2.f) * frame_ratio_frame_delta;
        const float interpolated = current_input_frame_index + num_frames_to_interpolate * current_frame_ratio + deltas;
        if (input_index < interpolated) {
            const double a = frame_ratio_frame_delta / 2.;
            const double b = current_frame_ratio + frame_ratio_frame_delta / 2.;
            const double c = current_input_frame_index - input_index;
            output_index = static_cast<float>((-b + sqrt_of(b * b - 4. * a * c)) / (2. * a));
        } else {
            output_index = input_index - current_input_frame_index - num_frames_to_interpolate * current_frame_ratio - deltas
                         + num_frames_to_interpolate * target_frame_ratio;
            output_index /= target_frame_ratio;
        }
    } else if (target_frame_ratio > 0.f) {
        output_index = (input_index - current_input_frame_index) / target_frame_ratio;
    }
    return output_index;
}

int32_t LinearResampler::num_input_frames_needed(int32_t num_output_frames) const
{
    if (num_output_frames > 0) {
        return ceil_to_int(map_output_frame_to_input_frame((float)(num_output_frames - 1)))
             + num_buffer_frames(num_output_frames);
    }
    return 0;
}

int32_t LinearResampler::num_buffer_frames(int32_t num_output_frames)
{
    return max_of(1, num_output_frames / 100) + 1;
}

int32_t LinearResampler::process_and_consume_audio(void* base, RingBuffer* in, const MultichannelView& out)
{
    if (num_channels <= 0 || out.num_channels != num_channels) return 0;
    int32_t num_out = out.num_frames;
    const int32_t available = (int32_t)in[0].num();
    int32_t required = num_input_frames_needed(num_out);

    if (available < required) {
        const int32_t pad = num_buffer_frames(num_out);
        num_out = floor_to_int((available - pad) / max_of(current_frame_ratio, target_frame_ratio)) - 1;
        num_out = max_of(num_out, 0);
        required = available;
    }

    if (num_out > 0) {
        if (required > (int32_t)work.count) return 0; // rings larger than init said
        float final_index = 0.f;
        int32_t to_pop = 0;
        float* scratch = work.get(base);
        for (int32_t channel = 0; channel < num_channels; ++channel) {
            in[channel].peek(base, scratch, (uint32_t)required);
            final_index = process_channel(scratch, required, out.channels[channel], num_out);
            to_pop = (int32_t)floor_of(final_index);
            in[channel].pop((uint32_t)to_pop);
        }

        if (num_frames_to_interpolate > 0) {
            if (num_frames_to_interpolate > num_out) {
                current_frame_ratio += num_out * frame_ratio_frame_delta;
                num_frames_to_interpolate -= num_out;
            } else {
                num_frames_to_interpolate = 0;
                current_frame_ratio = target_frame_ratio;
            }
        }
        current_input_frame_index = final_index - to_pop;
        // 5.9 counts the interpolated frames down a second time here; kept.
        num_frames_to_interpolate -= min_of(num_frames_to_interpolate, num_out);
    }
    return num_out;
}

float LinearResampler::process_channel(const float* in, int32_t num_in, float* out, int32_t num_out) const
{
    if (num_out < 1) return 0.f;

    if ((current_frame_ratio == 1.f) && (current_input_frame_index == 0.f) && (0 == num_frames_to_interpolate)) {
        for (int32_t i = 0; i < num_out; ++i) out[i] = in[i];
        return (float)num_out;
    }

    float ratio = current_frame_ratio;
    float index = current_input_frame_index;
    const int32_t last = num_in - 2; // 5.9 asserts lower + 1 < num_in
    const int32_t ramp = min_of(num_out, num_frames_to_interpolate);
    const auto sample = [in, last](float at) {
        int32_t lower = (int32_t)at;
        const float alpha = at - lower;
        if (lower > last) lower = last;
        return lerp(in[lower], in[lower + 1], alpha);
    };

    for (int32_t i = 0; i < ramp; ++i) {
        out[i] = sample(index);
        ratio += frame_ratio_frame_delta;
        index += ratio;
    }
    if (ramp < num_out) {
        ratio = target_frame_ratio;
        for (int32_t i = max_of(ramp, 0); i < num_out; ++i) {
            out[i] = sample(index);
            index += ratio;
        }
    }
    return index;
}

} // namespace dsp
} // namespace ag
} // namespace ages
