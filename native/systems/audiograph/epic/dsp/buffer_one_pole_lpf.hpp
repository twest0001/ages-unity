// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/BufferOnePoleLPF.h
//           Engine/Source/Runtime/SignalProcessing/Private/BufferOnePoleLPF.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A plain struct with init() instead of the constructor; pointer + count.
//  - FMath::Exp -> amath::exp. An empty buffer is ignored.
#ifndef AGES_AG_EPIC_DSP_BUFFER_ONE_POLE_LPF_HPP
#define AGES_AG_EPIC_DSP_BUFFER_ONE_POLE_LPF_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

struct BufferOnePoleLpf {
    float cutoff_frequency; // normalised: 0 = 0 Hz, 1 = Nyquist
    float b1;
    float a0;
    float z1;

    void init(float g)
    {
        cutoff_frequency = 0.0f;
        z1 = 0.0f;
        set_g(g);
    }
    void set_g(float g)
    {
        b1 = g;
        a0 = 1.0f - b1;
    }
    void reset()
    {
        set_g(0.0f);
        flush_audio();
    }
    void flush_audio() { z1 = 0.0f; }
    void set_frequency(float frequency)
    {
        if (!is_nearly_equal(frequency, cutoff_frequency)) {
            cutoff_frequency = frequency;
            set_g(amath::exp(-kPi * cutoff_frequency));
        }
    }
    void process_audio(const float* in, float* out, int32_t num)
    {
        if (num <= 0) return;
        float previous = z1;
        const float a = a0, b = b1;   // locals: the stores through `out` could alias them
        for (int32_t i = 0; i < num; ++i) {
            previous = in[i] * a + b * previous;
            out[i] = previous;
        }
        z1 = previous;
    }
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
