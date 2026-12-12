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
// Changes from 5.9.0: see flanger.hpp.
#include "epic/dsp/flanger.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

void Flanger::init(Carver& carver, float in_sample_rate)
{
    sample_rate = in_sample_rate;
    modulation_rate = 0.5f;
    modulation_depth = 0.5f;
    center_delay_msec = 0.5f;
    mix_level = 0.5f;
    lfo_phase = 0.f;
    delay_line.init(carver, sample_rate, kMaxDelaySec);
    delayed_signal_level = clamp_of(mix_level, 0.0f, 1.0f);
    non_delayed_signal_level = 1.0f - delayed_signal_level;
}

void Flanger::set_modulation_rate(float rate)
{
    const float clamped = clamp_of(rate, 0.0f, kMaxModulationRate);
    if (!is_nearly_equal(clamped, modulation_rate)) modulation_rate = clamped;
}

void Flanger::set_modulation_depth(float depth)
{
    const float clamped = clamp_of(depth, 0.0f, center_delay_msec);
    if (!is_nearly_equal(clamped, modulation_depth)) modulation_depth = clamped;
}

void Flanger::set_center_delay(float msec)
{
    const float clamped = clamp_of(msec, 0.0f, kMaxCenterDelay);
    if (!is_nearly_equal(clamped, center_delay_msec)) center_delay_msec = clamped;
}

void Flanger::set_mix_level(float level)
{
    const float clamped = clamp_of(level, 0.0f, 1.0f);
    if (!is_nearly_equal(clamped, mix_level)) {
        mix_level = clamped;
        delayed_signal_level = mix_level;
        non_delayed_signal_level = 1.0f - delayed_signal_level;
    }
}

void Flanger::process_audio(void* base, const float* in, int32_t num_samples, float* out)
{
    if (num_samples <= 0) return;
    const float lfo = amath::sin(lfo_phase);
    const float phase_per_sample = (modulation_rate * kTwoPi) / (sample_rate / (float)num_samples);
    float phase = lfo_phase + phase_per_sample;
    phase -= floor_of(phase / kTwoPi) * kTwoPi;
    lfo_phase = phase;

    delay_line.set_eased_delay_msec(modulation_depth * lfo + center_delay_msec, true);
    for (int32_t i = 0; i < num_samples; ++i) {
        const float x = in[i];
        const float delayed = delay_line.process_audio_sample(base, x);
        out[i] = delayed * delayed_signal_level + x * non_delayed_signal_level;
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
