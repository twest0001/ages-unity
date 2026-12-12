// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Delay.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - A plain struct; AudioBuffer is a Rel<float> in the op state, sized at init
//    for the whole buffer length (the 5.9 default: the grow-on-demand console
//    variable is off), so there is no ResizeIfNeeded.
//  - The console variable for the reset fade length is the constant 64.
//  - No virtual functions; methods that touch the buffer take its base.
//  - init() refuses a length that cannot be carved (state_bytes tells).
#ifndef AGES_AG_EPIC_DSP_DELAY_HPP
#define AGES_AG_EPIC_DSP_DELAY_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kDelayResetFadeLengthSamples = 64;

struct Delay {
    Rel<float> buffer;
    int32_t buffer_size;
    int32_t read_index;
    int32_t write_index;
    float sample_rate;
    float delay_in_samples;
    int32_t max_buffer_length_samples;
    ExponentialEase ease_delay_msec;
    float output_attenuation;
    float output_attenuation_db;
    float input_attenuation;
    float input_fade_gain_step;

    static uint64_t state_bytes(float sample_rate, float buffer_length_sec);
    void init(Carver& carver, float in_sample_rate, float buffer_length_sec);
    void reset(void* base);
    void reset_with_fade(void* base);
    void set_delay_msec(float delay_msec);
    void set_delay_samples(float delay_samples);
    void set_eased_delay_msec(float delay_msec, bool is_init = false);
    void set_ease_factor(float factor) { ease_delay_msec.set_ease_factor(factor); }
    void set_output_attenuation_db(float attenuation_db);
    float delay_length_samples() const { return delay_in_samples; }
    float read(const void* base) const;
    float read_delay_at(const void* base, float read_msec) const;
    void write_delay_and_inc(void* base, float input);
    float process_audio_sample(void* base, float input);
    void process_audio_buffer(void* base, const float* in, int32_t num, float* out);

private:
    void update(bool force = false);
    void write_to_buffer(float* samples, float input);
    void advance_indices();
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
