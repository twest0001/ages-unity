// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/Delay.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see delay.hpp.
#include "epic/dsp/delay.hpp"

#include "epic/dsp/array_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

// 5.9: AudioBufferSize = (int32)(InBufferLengthSec * InSampleRate) + 1. A length
// that is not finite, negative or huge is brought into range.
int32_t size_for(float sample_rate, float length_sec)
{
    const float samples = length_sec * sample_rate;
    if (!(samples > 0.f)) return 1;
    if (samples >= 67108864.f) return 67108864;
    return (int32_t)samples + 1;
}

} // namespace

uint64_t Delay::state_bytes(float sample_rate, float buffer_length_sec)
{
    return (uint64_t)size_for(sample_rate, buffer_length_sec) * sizeof(float) + 16;
}

void Delay::init(Carver& carver, float in_sample_rate, float buffer_length_sec)
{
    const int32_t size = size_for(in_sample_rate, buffer_length_sec);
    buffer = carver.take<float>((uint32_t)size); // zeroed
    buffer_size = size;
    sample_rate = in_sample_rate;
    max_buffer_length_samples = size;
    delay_in_samples = 0.0f;
    ease_delay_msec.init(0.0f, 0.0001f);
    output_attenuation = 1.0f;
    output_attenuation_db = 0.0f;
    input_attenuation = 1.f;
    input_fade_gain_step = 0.f;
    read_index = 0;
    write_index = 0;
    update(true);
}

void Delay::reset(void* base)
{
    float* samples = buffer.get(base);
    for (int32_t i = 0; i < buffer_size; ++i) samples[i] = 0.f;
    write_index = 0;
    read_index = 0;
    update(true);
}

void Delay::reset_with_fade(void* base)
{
    const int32_t num_to_fade = min_of(kDelayResetFadeLengthSamples, static_cast<int32_t>(delay_in_samples - 1));
    if (num_to_fade < 2) {
        reset(base);
        return;
    }
    float* samples = buffer.get(base);
    const bool split = write_index < read_index;
    input_fade_gain_step = 1.f / static_cast<float>(num_to_fade);
    input_attenuation = -1.0f - input_fade_gain_step;

    const auto zero = [samples](int32_t from, int32_t count) {
        for (int32_t i = 0; i < count; ++i) samples[from + i] = 0.f;
    };

    if (!split) {
        const int32_t num_to_zero = write_index - read_index - num_to_fade;
        array_fade(samples + read_index, num_to_fade, 1.0f, 0.0f);
        zero(read_index + num_to_fade, num_to_zero);
        return;
    }

    const int32_t num_to_zero = (buffer_size - read_index) + write_index - num_to_fade;
    const int32_t region1 = buffer_size - read_index;
    const int32_t region2 = write_index;
    if (num_to_fade < region1) {
        const int32_t zero1 = num_to_zero - region2;
        const int32_t zero2 = num_to_zero - zero1;
        array_fade(samples + read_index, num_to_fade, 1.0f, 0.0f);
        zero(read_index + num_to_fade, zero1);
        zero(0, zero2);
        return;
    }
    if (num_to_fade > region1) {
        const int32_t fade1 = buffer_size - read_index;
        const int32_t fade2 = num_to_fade - fade1;
        const int32_t zero_count = write_index - fade2;
        const float mid_gain = fade2 / static_cast<float>(num_to_fade);
        array_fade(samples + read_index, fade1, 1.0f, mid_gain);
        array_fade(samples, fade2, mid_gain, 0.0f);
        zero(fade2, zero_count);
        return;
    }
    array_fade(samples + read_index, buffer_size - read_index, 1.0f, 0.0f);
    zero(0, write_index);
}

void Delay::set_delay_msec(float delay_msec)
{
    const float new_delay = delay_msec * sample_rate * 0.001f;
    delay_in_samples = min_of(new_delay, (float)(max_buffer_length_samples - 1));
    update(true);
}

void Delay::set_delay_samples(float delay_samples)
{
    delay_in_samples = min_of(delay_samples, (float)(max_buffer_length_samples - 1));
    update(true);
}

void Delay::set_eased_delay_msec(float delay_msec, bool is_init)
{
    const float desired = delay_msec * sample_rate * 0.001f;
    const float target = min_of(desired, (float)(max_buffer_length_samples - 1));
    // 5.9: when the target needs no clamp it is set at once, without easing.
    if (is_nearly_equal(target, desired)) {
        set_delay_samples(target);
        return;
    }
    ease_delay_msec.set_value(delay_msec, is_init);
    if (is_init) delay_in_samples = target;
    update(is_init);
}

void Delay::set_output_attenuation_db(float attenuation_db)
{
    output_attenuation_db = attenuation_db;
    output_attenuation = convert_to_linear(output_attenuation_db);
}

float Delay::read(const void* base) const
{
    const float* samples = buffer.get(base);
    const float yn = samples[read_index];
    int32_t previous = read_index - 1;
    if (previous < 0) previous = buffer_size - 1;
    const float yn_previous = samples[previous];
    const float fraction = delay_in_samples - (int32_t)delay_in_samples;
    return lerp(yn, yn_previous, fraction);
}

float Delay::read_delay_at(const void* base, float read_msec) const
{
    const float* samples = buffer.get(base);
    float at = read_msec * ((float)sample_rate) / 1000.0f;
    // 5.9 assumes a read inside the buffer; clamp it so a bad value cannot overrun.
    at = (at > 0.f) ? min_of(at, (float)(buffer_size - 1)) : 0.f;
    int32_t index = write_index - (int32_t)at;
    if (index < 0) index += buffer_size;
    const float yn = samples[index];
    int32_t previous = index - 1;
    if (previous < 0) previous = buffer_size - 1;
    const float yn_previous = samples[previous];
    const float fraction = at - (int32_t)at;
    return lerp(yn, yn_previous, fraction);
}

void Delay::write_to_buffer(float* samples, float input)
{
    input_attenuation = min_of(input_attenuation + input_fade_gain_step, 1.f);
    samples[write_index] = input * max_of(input_attenuation, 0.f);
}

void Delay::advance_indices()
{
    if (++write_index >= buffer_size) write_index = 0;
    if (++read_index >= buffer_size) read_index = 0;
}

void Delay::write_delay_and_inc(void* base, float input)
{
    write_to_buffer(buffer.get(base), input);
    advance_indices();
}

float Delay::process_audio_sample(void* base, float input)
{
    update();
    write_to_buffer(buffer.get(base), input);
    const float yn = read(base);
    advance_indices();
    return output_attenuation * yn;
}

void Delay::process_audio_buffer(void* base, const float* in, int32_t num, float* out)
{
    float* samples = buffer.get(base);
    for (int32_t i = 0; i < num; ++i) {
        update();
        write_to_buffer(samples, in[i]);
        out[i] = output_attenuation * read(base);
        advance_indices();
    }
}

void Delay::update(bool force)
{
    if (!ease_delay_msec.is_done() || force) {
        if (!ease_delay_msec.is_done()) delay_in_samples = ease_delay_msec.next_value() * sample_rate * 0.001f;
        // A NaN delay becomes 0 (5.9 would index out of the buffer).
        if (!(delay_in_samples >= 0.f)) delay_in_samples = 0.f;
        delay_in_samples = clamp_of(delay_in_samples, 0.0f, (float)(max_buffer_length_samples - 1));
        read_index = write_index - (int32_t)delay_in_samples;
        if (read_index < 0) read_index += buffer_size;
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
