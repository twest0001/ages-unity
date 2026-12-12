// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/IntegerDelay.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see integer_delay.hpp.
#include "epic/dsp/integer_delay.hpp"

#include <string.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {
constexpr int32_t kMaxDelayLimit = 1 << 26;
}

uint64_t IntegerDelay::state_bytes(int32_t max_delay_samples)
{
    return ((uint64_t)clamp_of(max_delay_samples, 0, kMaxDelayLimit) + 1) * sizeof(float) + 16;
}

void IntegerDelay::init(Carver& carver, int32_t max_delay_samples, int32_t delay_samples)
{
    max_delay = clamp_of(max_delay_samples, 0, kMaxDelayLimit);
    line = carver.take<float>((uint32_t)max_delay + 1); // zeroed
    write_index = 0;
    delay = 0;
    set_delay_length_samples(delay_samples);
}

void IntegerDelay::set_delay_length_samples(int32_t delay_samples)
{
    delay = clamp_of(delay_samples, 0, max_delay);
}

void IntegerDelay::reset(void* base)
{
    float* samples = line.get(base);
    for (uint32_t i = 0; i < line.count; ++i) samples[i] = 0.f;
}

float IntegerDelay::process_audio_sample(void* base, float sample)
{
    float out;
    process_audio(base, &sample, &out, 1);
    return out;
}

void IntegerDelay::process_audio(void* base, const float* in, float* out, int32_t num)
{
    float* samples = line.get(base);
    const int32_t size = max_delay + 1;
    int32_t w = write_index;
    int32_t r = w - delay;
    if (r < 0) r += size;
    if (delay > 0 && in != out) {
        // A run of at most `delay` samples reads nothing it writes itself: copy
        // out the delayed run, then copy in the new one.
        while (num > 0) {
            const int32_t n = min_of(min_of(num, delay), min_of(size - w, size - r));
            memcpy(out, samples + r, sizeof(float) * (size_t)n);
            memcpy(samples + w, in, sizeof(float) * (size_t)n);
            in += n;
            out += n;
            num -= n;
            if ((w += n) == size) w = 0;
            if ((r += n) == size) r = 0;
        }
    } else if (delay == 0 && in != out) {
        // Straight through; the line still records the input for a longer delay.
        while (num > 0) {
            const int32_t n = min_of(num, size - w);
            memcpy(out, in, sizeof(float) * (size_t)n);
            memcpy(samples + w, in, sizeof(float) * (size_t)n);
            in += n;
            out += n;
            num -= n;
            if ((w += n) == size) w = 0;
        }
    } else {
        for (int32_t i = 0; i < num; ++i) {
            samples[w] = in[i];
            out[i] = samples[r];
            if (++w == size) w = 0;
            if (++r == size) r = 0;
        }
    }
    write_index = w;
}

int32_t IntegerDelay::peek_delay_line(const void* base, int32_t num, float* out) const
{
    const float* samples = line.get(base);
    const int32_t size = max_delay + 1;
    const int32_t count = clamp_of(num, 0, delay);
    int32_t r = write_index - max_delay;
    if (r < 0) r += size;
    const int32_t first = min_of(count, size - r);
    memcpy(out, samples + r, sizeof(float) * (size_t)first);
    memcpy(out + first, samples, sizeof(float) * (size_t)(count - first));
    return count;
}

} // namespace dsp
} // namespace ag
} // namespace ages
