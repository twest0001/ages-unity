// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/LateReflectionsFast.h
//           Engine/Source/Runtime/SignalProcessing/Private/LateReflectionsFast.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain structs with init(); every delay line and scratch buffer is carved
//    from the op state, sized at init from the sample rate and the internal
//    block size. No TUniquePtr.
//  - FastSin, the plate delays, the tap sums and the processing order are kept.
//  - FMath::Pow -> amath::pow.
//  - Input is a pointer, a frame count and a channel count (1 or 2).
//  - generate_plate_modulations steps its phases in locals (same arithmetic).
#ifndef AGES_AG_EPIC_DSP_LATE_REFLECTIONS_FAST_HPP
#define AGES_AG_EPIC_DSP_LATE_REFLECTIONS_FAST_HPP

#include <stdint.h>

#include "epic/dsp/buffer_one_pole_lpf.hpp"
#include "epic/dsp/dynamic_delay_apf.hpp"
#include "epic/dsp/integer_delay.hpp"
#include "epic/dsp/long_delay_apf.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kPlateNumTaps = 7;

struct LateReflectionsPlateDelays {
    int32_t modulated_base;
    int32_t modulated_delta;
    int32_t delay_a;
    int32_t delay_b;
    int32_t delay_c;
    int32_t delay_d;
    int32_t apf;
    int32_t delay_e;
    int32_t delay_f;
    int32_t delay_g;
    int32_t delay_h;
    int32_t delay_i;

    static LateReflectionsPlateDelays default_left(float sample_rate);
    static LateReflectionsPlateDelays default_right(float sample_rate);
};

// One side of the plate: modulated all-pass, delays A-D, damping low pass,
// all-pass, delays E-I, with seven output taps.
struct LateReflectionsPlate {
    LateReflectionsPlateDelays delays;
    float dampening;
    float decay;
    float density;
    int32_t num_internal_samples;
    DynamicDelayApf modulated_apf;
    IntegerDelay delay_a;
    IntegerDelay delay_b;
    IntegerDelay delay_c;
    IntegerDelay delay_d;
    BufferOnePoleLpf lpf;
    LongDelayApf apf;
    IntegerDelay delay_e;
    IntegerDelay delay_f;
    IntegerDelay delay_g;
    IntegerDelay delay_h;
    IntegerDelay delay_i;
    Rel<float> work_a;
    Rel<float> work_b;
    Rel<float> work_c;
    Rel<float> taps[kPlateNumTaps];

    void init(Carver& carver, float sample_rate, int32_t max_internal_samples, const LateReflectionsPlateDelays& in);
    // `num` <= num_internal_samples; the results are left in taps[].
    void process_audio_frames(void* base, const float* in, const float* feedback, const float* modulations,
                              int32_t num);
    void flush_audio(void* base);
    void state_holes(StateHoles* out) const; // scratch and free ring slots
    void set_density(float in_density);
    void set_dampening(float in_dampening);
    void set_decay(float in_decay) { decay = in_decay; }
    int32_t peek_delay_line(const void* base, int32_t num, float* out) const
    {
        return delay_i.peek_delay_line(base, num, out);
    }
};

struct LateReflectionsFastSettings {
    float late_delay_msec;
    float late_gain_db;
    float bandwidth;
    float diffusion;
    float dampening;
    float decay;
    float density;

    static LateReflectionsFastSettings defaults() { return {0.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f}; }
    void clamp(); // to the 5.9 limits
    bool operator==(const LateReflectionsFastSettings& o) const;
    bool operator!=(const LateReflectionsFastSettings& o) const { return !(*this == o); }
};

constexpr float kLateReflectionsMaxDelayMsec = 2000.0f;

// The plate reverb tail: mono or stereo in, stereo out.
struct LateReflectionsFast {
    float sample_rate;
    float gain;
    float modulation_phase;
    float modulation_quad_phase;
    float modulation_phase_increment;
    int32_t num_internal_samples;
    LateReflectionsFastSettings settings;
    IntegerDelay pre_delay;
    BufferOnePoleLpf input_lpf;
    LongDelayApf apf1;
    LongDelayApf apf2;
    LongDelayApf apf3;
    LongDelayApf apf4;
    LateReflectionsPlate left_plate;
    LateReflectionsPlate right_plate;
    Rel<float> left_modulations;
    Rel<float> right_modulations;
    Rel<float> work_a;
    Rel<float> work_b;
    Rel<float> work_c;

    void init(Carver& carver, float in_sample_rate, int32_t max_internal_samples,
              const LateReflectionsFastSettings& in_settings);
    void set_settings(const LateReflectionsFastSettings& in_settings);
    // `in` holds num_frames * num_channels interleaved samples.
    void process_audio(void* base, const float* in, int32_t num_frames, int32_t num_channels, float* out_left,
                       float* out_right);
    void flush_audio(void* base);
    // What a saved state can leave out. `pre_delay_fixed`: the late delay cannot
    // change any more, so pre-delay history older than the delay is never read.
    void state_holes(StateHoles* out, bool pre_delay_fixed) const;

private:
    void apply_settings();
    void generate_plate_modulations(void* base, int32_t num);
    void process_audio_block(void* base, const float* in, int32_t num_frames, int32_t num_channels, float* out_left,
                             float* out_right);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
