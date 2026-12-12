// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/SineWaveTableOsc.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A plain struct set up by init() / init_default() (no virtual destructor).
//  - The lazily built static TArray table is a constexpr array (see the .cpp).
#ifndef AGES_AG_EPIC_DSP_SINE_WAVE_TABLE_OSC_HPP
#define AGES_AG_EPIC_DSP_SINE_WAVE_TABLE_OSC_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kSineWaveTableSize = 4096;
const float* sine_wave_table(); // kSineWaveTableSize entries

struct SineWaveTableOsc {
    float frequency_hz;
    float sample_rate;
    float read_index;
    float phase_increment;
    float initial_phase;
    float instantaneous_phase;

    void init_default(); // the 5.9 constructor: 440 Hz at 48 kHz, phase 0
    void init(float in_sample_rate, float in_frequency_hz, float in_phase);
    void set_sample_rate(float in_sample_rate);
    void reset();
    void set_frequency_hz(float in_frequency_hz);
    void set_phase(float in_phase);
    void generate(float* out, int32_t num);
    void update_phase_increment();
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
