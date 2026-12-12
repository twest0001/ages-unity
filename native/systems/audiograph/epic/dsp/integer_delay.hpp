// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/IntegerDelay.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - 5.9 keeps the line in an FAlignedBlockBuffer pre-filled with Max zeros; here
//    it is a ring of the last Max samples in the op state, with the same output
//    (input delayed by NumDelaySamples) and the same PeekDelayLine contents
//    (the oldest samples of the whole Max-long line).
//  - TArrayView -> pointer + count; the internal block size parameter is gone.
//  - Blocks are copied in runs instead of sample by sample (same samples).
#ifndef AGES_AG_EPIC_DSP_INTEGER_DELAY_HPP
#define AGES_AG_EPIC_DSP_INTEGER_DELAY_HPP

#include <stdint.h>

#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct IntegerDelay {
    Rel<float> line; // max_delay + 1 samples
    int32_t max_delay;
    int32_t delay;
    int32_t write_index;

    static uint64_t state_bytes(int32_t max_delay_samples);
    void init(Carver& carver, int32_t max_delay_samples, int32_t delay_samples);
    void set_delay_length_samples(int32_t delay_samples); // clamped to [0, max]
    int32_t num_delay_samples() const { return delay; }
    void reset(void* base);
    float process_audio_sample(void* base, float sample);
    void process_audio(void* base, const float* in, float* out, int32_t num);
    // Copies min(num, delay) of the oldest samples; returns how many.
    int32_t peek_delay_line(const void* base, int32_t num, float* out) const;
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
