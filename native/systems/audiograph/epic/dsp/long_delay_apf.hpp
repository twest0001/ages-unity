// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/LongDelayAPF.h
//           Engine/Source/Runtime/SignalProcessing/Private/LongDelayAPF.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - 5.9 processes in blocks through an FAlignedBlockBuffer pre-filled with
//    NumDelaySamples zeros; here it is a ring of NumDelaySamples in the op state
//    processed in order, with the same output (four samples at a time where they
//    use different slots).
//  - One process function; the delay-sample output is optional.
#ifndef AGES_AG_EPIC_DSP_LONG_DELAY_APF_HPP
#define AGES_AG_EPIC_DSP_LONG_DELAY_APF_HPP

#include <stdint.h>

#include "src/ag_op.hpp"
#include "src/simd.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct LongDelayApf {
    Rel<float> line;
    int32_t position;
    float g;

    void init(Carver& carver, float in_g, int32_t num_delay_samples)
    {
        line = carver.take<float>((uint32_t)(num_delay_samples < 1 ? 1 : num_delay_samples)); // zeroed
        position = 0;
        g = in_g;
    }
    void set_g(float in_g) { g = in_g; }
    void reset(void* base)
    {
        float* samples = line.get(base);
        for (uint32_t i = 0; i < line.count; ++i) samples[i] = 0.0f;
        position = 0;
    }
    // `out` may equal `in`. `out_delay` (may be null) gets what is written to the
    // delay line and must not overlap the other buffers.
    void process_audio(void* base, const float* in, float* out, float* out_delay, int32_t num)
    {
        float* samples = line.get(base);
        const simd::Float4 gain = simd::splat(g), minus_gain = simd::splat(-g);
        while (num > 0) {
            // Up to the end of the ring every sample has its own slot, so four
            // can be taken at once.
            const int32_t room = (int32_t)line.count - position;
            const int32_t n = num < room ? num : room;
            float* slot = samples + position;
            int32_t i = 0;
            for (; i + 4 <= n; i += 4) {
                const simd::Float4 delayed = simd::load(slot + i);
                const simd::Float4 fed = delayed * gain + simd::load(in + i);
                simd::store(slot + i, fed);
                if (out_delay) simd::store(out_delay + i, fed);
                simd::store(out + i, fed * minus_gain + delayed);
            }
            for (; i < n; ++i) {
                const float delayed = slot[i];
                const float fed = delayed * g + in[i];
                slot[i] = fed;
                if (out_delay) out_delay[i] = fed;
                out[i] = fed * -g + delayed;
            }
            in += n;
            out += n;
            if (out_delay) out_delay += n;
            num -= n;
            if ((position += n) == (int32_t)line.count) position = 0;
        }
    }
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
