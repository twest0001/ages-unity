// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/TapDelayPitchShifter.h
//           Engine/Source/Runtime/SignalProcessing/Private/TapDelayPitchShifter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see tap_delay_pitch_shifter.hpp.
#include "epic/dsp/tap_delay_pitch_shifter.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

// FMath::Wrap(x, 0, 1): both ends are reachable.
float wrap_unit(float x)
{
    if (x < 0.0f) {
        const float v = 0.0f - x;
        const float mod = v - floor_of(v);
        return mod != 0.0f ? 1.0f - mod : 0.0f;
    }
    if (x > 1.0f) {
        const float v = x - 1.0f;
        const float mod = v - floor_of(v);
        return mod != 0.0f ? mod : 1.0f;
    }
    return x;
}

} // namespace

void TapDelayPitchShifter::init(float in_sample_rate, float pitch_shift, float delay_length)
{
    sample_rate = in_sample_rate;
    current_target_delay_length = clamp_delay_length(delay_length);
    current_delay_length.init(current_target_delay_length);
    current_pitch_shift = clamp_pitch_shift(pitch_shift);
    current_pitch_shift_ratio = get_frequency_multiplier(current_pitch_shift);
    phasor_phase = 0.0f;
    update_phasor_increment();
}

void TapDelayPitchShifter::update_phasor_increment()
{
    const float length_seconds = 0.001f * max_of(current_delay_length.peek(), 1.0f);
    const float phasor_frequency = (1.0f - current_pitch_shift_ratio) / length_seconds;
    phasor_phase_increment = phasor_frequency / sample_rate;
}

void TapDelayPitchShifter::set_delay_length(float msec)
{
    const float clamped = clamp_delay_length(msec);
    if (!is_nearly_equal(clamped, current_target_delay_length)) {
        current_target_delay_length = msec; // unclamped, as in 5.9
        current_delay_length.set_value(clamped);
        update_phasor_increment();
    }
}

void TapDelayPitchShifter::set_pitch_shift(float semitones)
{
    const float clamped = clamp_pitch_shift(semitones);
    if (!is_nearly_equal(clamped, current_pitch_shift)) {
        current_pitch_shift = clamped;
        current_pitch_shift_ratio = get_frequency_multiplier(current_pitch_shift);
        update_phasor_increment();
    }
}

void TapDelayPitchShifter::set_pitch_shift_ratio(float ratio)
{
    if (!is_nearly_equal(ratio, current_pitch_shift_ratio)) {
        current_pitch_shift_ratio = ratio;
        update_phasor_increment();
    }
}

float TapDelayPitchShifter::read_doppler_shifted_tap(const Delay& delay, const void* base, float read_offset_msec)
{
    if (!current_delay_length.is_done()) {
        update_phasor_increment();
        current_delay_length.next_value();
    }
    const float shifted = phasor_phase + 0.5f;
    const float phase_offset = shifted - floor_of(shifted);
    const float read1 = read_offset_msec + current_delay_length.peek() * phasor_phase;
    const float read2 = read_offset_msec + current_delay_length.peek() * phase_offset;
    const float gain1 = amath::cos(kPi * (phasor_phase - 0.5f));
    const float gain2 = amath::cos(kPi * (phase_offset - 0.5f));
    phasor_phase += phasor_phase_increment;
    phasor_phase = wrap_unit(phasor_phase);
    const float sample1 = gain1 * delay.read_delay_at(base, read1);
    const float sample2 = gain2 * delay.read_delay_at(base, read2);
    return sample1 + sample2;
}

void TapDelayPitchShifter::process_audio(Delay& delay, void* base, const float* in, int32_t num_frames, float* out)
{
    for (int32_t i = 0; i < num_frames; ++i) {
        const float x = in[i];
        out[i] = read_doppler_shifted_tap(delay, base);
        delay.write_delay_and_inc(base, x);
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
