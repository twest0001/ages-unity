// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Flanger.h
//           Engine/Source/Runtime/SignalProcessing/Private/Flanger.cpp
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct; the delay line is carved at init.
//  - The line holds 0.1 s instead of 5 s. The delay is at most 40 ms (20 ms
//    centre plus 20 ms depth), so the output is the same.
//  - The LFO is the single value FSinOsc2DRotation gives for a one-sample
//    buffer, computed with amath::sin instead of VectorSinCos.
#ifndef AGES_AG_EPIC_DSP_FLANGER_HPP
#define AGES_AG_EPIC_DSP_FLANGER_HPP

#include <stdint.h>

#include "epic/dsp/delay.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct Flanger {
    static constexpr float kMaxDelaySec = 0.1f;
    static constexpr float kMaxModulationRate = 20.0f;
    static constexpr float kMaxCenterDelay = 20.0f;

    Delay delay_line;
    float modulation_rate;
    float modulation_depth;
    float center_delay_msec;
    float mix_level;
    float delayed_signal_level;
    float non_delayed_signal_level;
    float lfo_phase;
    float sample_rate;

    void init(Carver& carver, float in_sample_rate);
    void set_modulation_rate(float rate);
    void set_modulation_depth(float depth); // limited to the centre delay already set
    void set_center_delay(float msec);
    void set_mix_level(float level);
    // One block. The LFO advances once per call. `out` may equal `in`.
    void process_audio(void* base, const float* in, int32_t num_samples, float* out);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
