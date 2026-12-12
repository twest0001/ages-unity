// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Private/WaveTableSampler.cpp
//           Engine/Plugins/Runtime/WaveTable/Source/WaveTable/Public/WaveTableSampler.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - One call renders from a host-owned state instead of a sampler object; float tables only.
//  - Frequency is Hz with an output sample rate, not cycles per block. Frequency modulation is in Hz and added (5.9 multiplies), and the position accumulates per sample.
//  - Positions are wrapped into the table for either sign of frequency.
//  - A one-shot ends when the position passes either end of the table and then writes the offset.
//  - No sync triggers, max-value interpolation or single-sample mode.
#include "epic/table/sampler.hpp"

#include <math.h>

namespace ages {
namespace am {
namespace {

float frac(float v) { return v - floorf(v); }

/* The y part of the unit vector along (2, delta). */
float tangent(float delta) { return delta / sqrtf(4.0f + delta * delta); }

float read_table(const float* table, uint32_t count, float position, int32_t interpolation)
{
    const uint32_t whole = uint32_t(position);
    const uint32_t i = whole % count;
    const float p0 = table[i];
    if (interpolation == AGES_AM_INTERP_NONE) return p0;
    const float p1 = table[(i + 1u) % count];
    const float a = position - float(whole);
    if (interpolation == AGES_AM_INTERP_LINEAR) return p0 + a * (p1 - p0);
    const float previous = table[(i + count - 1u) % count];
    const float t0 = tangent(p1 - previous);
    const float t1 = tangent(table[(i + 1u) % count] - p0);
    const float a2 = a * a;
    const float a3 = a2 * a;
    return (2.0f * a3 - 3.0f * a2 + 1.0f) * p0 + (a3 - 2.0f * a2 + a) * t0 + (a3 - a2) * t1 +
           (-2.0f * a3 + 3.0f * a2) * p1;
}

} // namespace

void table_sample(const float* table, uint32_t count, const ages_am_table_render& render)
{
    ages_am_table_state& state = *render.state;
    const float size = float(count);
    const bool one_shot = (render.flags & AGES_AM_TABLE_FLAG_ONE_SHOT) != 0;
    const float per_hz = size / render.sample_rate;
    float position = __builtin_isfinite(state.index) ? state.index : 0.0f;
    if (!one_shot) {
        state.flags &= ~AGES_AM_TABLE_STATE_FINISHED;
        position = frac(position / size) * size;
    }
    float last = state.last_value;
    for (uint32_t n = 0; n < render.frames; ++n) {
        if (one_shot && (position >= size || position < 0.0f)) state.flags |= AGES_AM_TABLE_STATE_FINISHED;
        if (one_shot && (state.flags & AGES_AM_TABLE_STATE_FINISHED)) {
            last = render.offset;
            render.out[n] = last;
            continue;
        }
        const float phase = render.phase + (render.phase_mod ? render.phase_mod[n] : 0.0f);
        float read = position + (__builtin_isfinite(phase) ? frac(phase) * size : 0.0f);
        read = frac(read / size) * size;
        if (!(read >= 0.0f && read < size)) read = 0.0f;
        last = read_table(table, count, read, render.interpolation) * render.amplitude + render.offset;
        render.out[n] = last;
        const float hz = render.frequency + (render.frequency_mod ? render.frequency_mod[n] : 0.0f);
        const float step = hz * per_hz;
        if (__builtin_isfinite(step)) {
            position += step;
            if (!one_shot) position = frac(position / size) * size;
        }
    }
    state.index = position;
    state.last_value = last;
}

} // namespace am
} // namespace ages
