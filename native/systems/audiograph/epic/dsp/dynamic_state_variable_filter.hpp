// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DynamicStateVariableFilter.h
//           Engine/Source/Runtime/SignalProcessing/Private/DynamicStateVariableFilter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct with up to 8 channels.
//  - init computes the filter coefficient of the initial 1000 Hz and the slope
//    of the initial ratio. 5.9 computes them only when a setter changes the
//    value, so a node left at 1000 Hz does not filter at all.
//  - FMath::Tan -> amath::tan; two-point Lagrange interpolation written out.
#ifndef AGES_AG_EPIC_DSP_DYNAMIC_STATE_VARIABLE_FILTER_HPP
#define AGES_AG_EPIC_DSP_DYNAMIC_STATE_VARIABLE_FILTER_HPP

#include <stdint.h>

#include "epic/dsp/envelope_follower.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxDynamicFilterChannels = 8;

enum class DynamicFilterType : int32_t { Bell, LowShelf, HighShelf };

struct DynamicStateVariableFilter {
    struct Coefficients {
        float g, k, a0, a1, a2, a3, m0, m1, m2;
    };
    struct State {
        float v1, v2, v3, z1, z2;
        void process_sample(const Coefficients& c, float in)
        {
            v3 = in - z2;
            v1 = (c.a1 * z1) + (c.a2 * v3);
            v2 = z2 + (c.a2 * z1) + c.a3 * v3;
            z1 = 2.f * v1 - z1;
            z2 = 2.f * v2 - z2;
        }
    };

    InlineEnvelopeFollower envelope;
    State key_state;
    State state[kMaxDynamicFilterChannels];
    Coefficients key_vars;
    Coefficients output_vars;
    float sample_rate;
    float frequency;
    float q;
    float one_over_q;
    float threshold_db;
    float dynamic_range_db;
    float ratio;
    float gain_db;
    float knee;
    float half_knee;
    float scaled_gain_linear;
    float slope_factor;
    int32_t num_channels;
    DynamicFilterType filter_type;
    int32_t needs_update;

    void init(float in_sample_rate, int32_t channels);
    void reset(); // the filters; the envelope follower keeps its value, as in 5.9
    // Interleaved; `key` null means the input is the key. `out` may equal `in`.
    void process_audio(const float* in, float* out, const float* key, int32_t num_samples);

    void set_frequency(float in);
    void set_q(float in);
    void set_gain(float in);
    void set_filter_type(DynamicFilterType in);
    void set_analog(bool in) { envelope.set_analog(in); }
    void set_attack_time(float msec) { envelope.set_attack_time(msec > 0.f ? msec : 0.f); }
    void set_release_time(float msec) { envelope.set_release_time(msec > 0.f ? msec : 0.f); }
    void set_threshold(float db);
    void set_env_mode(PeakMode mode) { envelope.set_mode(mode); }
    void set_dynamic_range(float db);
    void set_ratio(float in);
    void set_knee(float in);
    float gain_reduction() const { return scaled_gain_linear * 2.f; }

private:
    void update_pre_filter_variables();
    void update_post_filter_variables();
    float calculate_gain(float key_envelope) const;
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
