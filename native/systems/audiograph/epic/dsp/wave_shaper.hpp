// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/WaveShaper.h
//           Engine/Source/Runtime/SignalProcessing/Private/WaveShaper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct. FMath::Atan -> amath::atan. No single-sample ProcessAudio.
#ifndef AGES_AG_EPIC_DSP_WAVE_SHAPER_HPP
#define AGES_AG_EPIC_DSP_WAVE_SHAPER_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

enum class WaveShaperType : int32_t { Sin, ATan, Tanh, Cubic, HardClip };

struct WaveShaper {
    float amount;
    float output_gain;
    float bias;
    WaveShaperType type;
    float one_over_atan_amount;
    float one_over_tanh_amount;

    void init();
    void set_amount(float in);
    void set_bias(float in);
    void set_output_gain_db(float db);
    void set_output_gain_linear(float gain) { output_gain = gain; }
    void set_type(WaveShaperType in) { type = in; }
    void process_audio(const float* in, float* out, int32_t num) const; // out may be in
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
