// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/GrainDelay.h
//           Engine/Source/Runtime/SignalProcessing/Private/GrainDelay.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see grain_delay.hpp.
#include "epic/dsp/grain_delay.hpp"

namespace ages {
namespace ag {
namespace dsp {

void GrainDelay::init(Carver& carver, float in_sample_rate, float in_max_delay_seconds)
{
    sample_rate = in_sample_rate;
    max_delay_seconds = max_of(in_max_delay_seconds, 0.0f);
    num_grains = 0;
    num_free = 0;
    num_active = 0;
    feedback_amount = 0.0f;
    last_frame = 0.0f;
    max_grains = 16;
    pitch_shift_ratio_base = 1.0f;

    const float rounding_seconds = 1.f / in_sample_rate;
    const float max_tap_seconds = (TapDelayPitchShifter::kMaxDelayLength + 1.f) / 1000.f;
    line.init(carver, sample_rate, max_delay_seconds + max_tap_seconds + rounding_seconds);

    envelope_type = GrainEnvelopeType::Gaussian;
    generate_grain_envelope(envelope, kEnvelopeSampleCount, envelope_type);

    dynamics.init(carver, sample_rate, 1);
    dynamics.set_lookahead_msec(3.0f);
    dynamics.set_attack_time(0.0f);
    dynamics.set_release_time(10.0f);
    dynamics.set_threshold(-6.0f);
    dynamics.set_knee_bandwidth(3.0f);
    dynamics.set_input_gain(0.0f);
    dynamics.set_output_gain(0.0f);
    dynamics.set_analog_mode(false);
    dynamics.set_peak_mode(PeakMode::Peak);
    dynamics.set_processing_mode(DynamicsMode::Limiter);
}

void GrainDelay::set_envelope(GrainEnvelopeType type)
{
    if (envelope_type != type) {
        envelope_type = type;
        generate_grain_envelope(envelope, kEnvelopeSampleCount, envelope_type);
    }
}

void GrainDelay::apply_pitch_ratio(Grain& grain) const
{
    const float duration_msec = 1000.0f * grain.duration_frames / sample_rate;
    grain.pitch_shifter.set_delay_length(duration_msec);
    grain.pitch_shifter.set_pitch_shift_ratio(pitch_shift_ratio_base * grain.pitch_shift_ratio_offset);
}

void GrainDelay::set_base_pitch_shift_ratio(float ratio)
{
    if (!is_nearly_equal(ratio, pitch_shift_ratio_base)) {
        pitch_shift_ratio_base = ratio;
        for (int32_t i = 0; i < num_active; ++i) apply_pitch_ratio(grains[active_grains[i]]);
    }
}

void GrainDelay::spawn_grain(float delay_msec, float duration_msec, float pitch_ratio_offset)
{
    if (num_active >= max_of(max_grains, (int32_t)1)) return;
    int32_t id;
    if (num_free == 0) {
        if (num_grains >= kMaxGrainCapacity) return;
        id = num_grains++;
    } else {
        id = free_grains[--num_free];
    }
    const float duration_seconds = 0.001f * duration_msec;
    Grain& grain = grains[id];
    grain.num_frames_rendered = 0.0f;
    grain.delay_tap_position_msec = delay_msec;
    grain.duration_frames = max_of(duration_seconds * sample_rate, 1.0f);
    grain.pitch_shift_ratio_offset = pitch_ratio_offset;
    grain.pitch_shifter.init(sample_rate, 0.0f, 1000.0f * duration_seconds);
    apply_pitch_ratio(grain);
    active_grains[num_active++] = id;
}

float GrainDelay::synthesize_frame(void* base)
{
    float frame = 0.0f;
    for (int32_t i = num_active - 1; i >= 0; --i) {
        const int32_t id = active_grains[i];
        Grain& grain = grains[id];
        const float fraction = min_of(grain.num_frames_rendered / grain.duration_frames, 1.0f);
        const float volume = grain_envelope_value(envelope, kEnvelopeSampleCount, fraction);
        const float shifted = grain.pitch_shifter.read_doppler_shifted_tap(line, base, grain.delay_tap_position_msec);
        frame += volume * shifted;
        grain.num_frames_rendered += 1.0f;
        if (grain.num_frames_rendered >= grain.duration_frames) {
            free_grains[num_free++] = id;
            active_grains[i] = active_grains[--num_active];
        }
    }
    dynamics.process_audio(base, &frame, 1, &frame);
    return frame;
}

void GrainDelay::synthesize_audio(void* base, int32_t start_frame, int32_t end_frame, const float* in, float* out)
{
    for (int32_t i = start_frame; i < end_frame + 1; ++i) {
        line.write_delay_and_inc(base, in[i] + feedback_amount * last_frame);
        last_frame = synthesize_frame(base);
        out[i] = last_frame;
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
