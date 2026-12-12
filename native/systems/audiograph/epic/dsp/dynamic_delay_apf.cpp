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
// Changes from 5.9.0: see dynamic_delay_apf.hpp.
#include "epic/dsp/dynamic_delay_apf.hpp"

#include <string.h>

#include "epic/dsp/array_math.hpp"
#include "src/simd.hpp"

namespace ages {
namespace ag {
namespace dsp {

void DynamicDelayApf::init(Carver& carver, float in_g, int32_t in_min_delay, int32_t in_max_delay,
                           int32_t max_internal_samples, float sample_rate)
{
    ease_time_sec = 1.f;
    min_delay = max_of(in_min_delay, (int32_t)2);
    max_delay = max_of(in_max_delay, min_delay);
    num_delay_samples = min_delay - 1;
    num_internal_samples = max_internal_samples;
    g.init(sample_rate);
    g.set_value(in_g);

    const int32_t max_buffer = min_of(num_delay_samples, max_internal_samples);
    if (num_internal_samples > max_buffer) {
        num_internal_samples = max_buffer;
        num_internal_samples -= (num_internal_samples % 4);
    }
    num_internal_samples = max_of(num_internal_samples, (int32_t)1);

    max_fractional_delay = max_delay - min_delay + 1;
    history_position = 0;
    integer_line.init(carver, (uint32_t)(num_delay_samples + num_internal_samples));
    history = carver.take<float>((uint32_t)max_fractional_delay + 2);
    linear = carver.take<float>(history.count + (uint32_t)num_internal_samples);
    work_a = carver.take<float>((uint32_t)num_internal_samples);
    work_b = carver.take<float>((uint32_t)num_internal_samples);
    line_input = carver.take<float>((uint32_t)num_internal_samples);
    // The line starts holding num_delay_samples zeros: the slots are already zero.
    integer_line.write = (uint32_t)num_delay_samples;
}

void DynamicDelayApf::reset(void* base)
{
    integer_line.clear();
    integer_line.push_zeros(base, (uint32_t)(min_delay - 1));
    float* past = history.get(base);
    for (uint32_t i = 0; i < history.count; ++i) past[i] = 0.0f;
    history_position = 0;
}

void DynamicDelayApf::state_holes(StateHoles* out) const
{
    out->add_ring(integer_line.data, integer_line.write, integer_line.slots() - integer_line.num());
    out->add(work_a);
    out->add(work_b);
    out->add(line_input);
    out->add(linear);
}

void DynamicDelayApf::process_audio(void* base, const float* in, const float* delays, float* out, int32_t num)
{
    int32_t position = 0;
    while (position < num) {
        const int32_t n = min_of(num - position, num_internal_samples);
        process_block(base, in + position, delays + position, n, out + position);
        position += n;
    }
}

// Fractional delay of what leaves the integer line: linear interpolation `delays`
// samples back in `in` and the history before it.
void DynamicDelayApf::fractional_delay(void* base, const float* in, const float* delays, int32_t num, float* out)
{
    float* past = history.get(base);
    const int32_t size = (int32_t)history.count;
    // The history in time order with the new samples after it: no wrap in the loop.
    float* line = linear.get(base);
    const int32_t before = size - 1;
    // past[(history_position + 1 + i) % size] for i < before, as two runs.
    const int32_t start = (history_position + 1) % size;
    const int32_t run = min_of(before, size - start);
    memcpy(line, past + start, sizeof(float) * (size_t)run);
    memcpy(line + run, past, sizeof(float) * (size_t)(before - run));
    float* now = line + before;
    memcpy(now, in, sizeof(float) * (size_t)num);

    const float shift = (float)num_delay_samples;
    const float longest = (float)max_fractional_delay;
    const simd::Float4 shift4 = simd::splat(shift), longest4 = simd::splat(longest);
    const simd::Float4 zero = simd::splat(0.0f), one = simd::splat(1.0f);
    int32_t i = 0;
    for (; i + 4 <= num; i += 4) {
        simd::Float4 delay = simd::load(delays + i) - shift4;
        delay = delay < zero ? zero : (delay < longest4 ? delay : longest4); // as clamp_of
        const simd::Int4 whole = __builtin_convertvector(delay, simd::Int4); // delay >= 0
        const simd::Float4 upper_coefficient = delay - __builtin_convertvector(whole, simd::Float4);
        const simd::Float4 lower_coefficient = one - upper_coefficient;
        const float* p0 = now + i - whole[0];
        const float* p1 = now + i + 1 - whole[1];
        const float* p2 = now + i + 2 - whole[2];
        const float* p3 = now + i + 3 - whole[3];
        const simd::Float4 lower = {p0[0], p1[0], p2[0], p3[0]};
        const simd::Float4 upper = {p0[-1], p1[-1], p2[-1], p3[-1]};
        simd::store(out + i, lower * lower_coefficient + upper * upper_coefficient);
    }
    for (; i < num; ++i) {
        const float delay = clamp_of(delays[i] - shift, 0.0f, longest);
        const int32_t whole = floor_to_int(delay);
        const float upper_coefficient = delay - (float)whole;
        out[i] = now[i - whole] * (1.0f - upper_coefficient) + now[i - whole - 1] * upper_coefficient;
    }

    // The ring ends up as if the samples had gone in one at a time.
    int32_t k = num > size ? num - size : 0;
    for (int32_t at = (history_position + k) % size; k < num; ++k) {
        past[at] = in[k];
        if (++at == size) at = 0;
    }
    history_position = (history_position + num) % size;
}

void DynamicDelayApf::process_block(void* base, const float* in, const float* delays, int32_t num, float* out)
{
    float* a = work_a.get(base);
    float* b = work_b.get(base);
    float* input = line_input.get(base);
    integer_line.peek(base, a, (uint32_t)num);
    fractional_delay(base, a, delays, num, b);

    const float last_g = g.next_value();
    const float curr_g = g.next_value(num - 1);

    array_fade(b, num, last_g, curr_g, a);
    array_sum(in, a, input, num);

    integer_line.pop((uint32_t)num);
    integer_line.push(base, input, (uint32_t)num);

    array_fade(input, num, -last_g, -curr_g);
    array_sum(input, b, out, num);
}

} // namespace dsp
} // namespace ag
} // namespace ages
