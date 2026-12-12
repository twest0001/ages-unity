// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DynamicStateVariableFilter.h
//           Engine/Source/Runtime/SignalProcessing/Private/DynamicStateVariableFilter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see dynamic_state_variable_filter.hpp.
#include "epic/dsp/dynamic_state_variable_filter.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {
constexpr float kMinVolumeDb = -160.f;
constexpr float kMinFilterFrequency = 20.0f;
constexpr int32_t kControlBlockFrames = 64;
} // namespace

void DynamicStateVariableFilter::init(float in_sample_rate, int32_t channels)
{
    sample_rate = in_sample_rate;
    num_channels = clamp_of(channels, (int32_t)1, kMaxDynamicFilterChannels);
    filter_type = DynamicFilterType::Bell;
    frequency = 1000.f;
    q = 1.f;
    one_over_q = 1.f;
    threshold_db = -12.f;
    dynamic_range_db = 0.f;
    ratio = 1.5f;
    gain_db = 1.f;
    knee = 12.f;
    half_knee = 6.f;
    scaled_gain_linear = 1.f;
    slope_factor = 1.0f - 1.0f / ratio;
    key_vars = Coefficients{0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    output_vars = key_vars;
    key_vars.g = amath::tan(kPi * frequency * (1.f / sample_rate));
    needs_update = 1;
    reset();
    envelope.init(in_sample_rate, 10.0f, 100.0f, PeakMode::Peak, true);
}

void DynamicStateVariableFilter::reset()
{
    for (int32_t c = 0; c < kMaxDynamicFilterChannels; ++c) state[c] = State{};
    key_state = State{};
}

void DynamicStateVariableFilter::update_pre_filter_variables()
{
    key_vars.k = one_over_q;
    key_vars.a1 = 1.f / (1.f + key_vars.g * (key_vars.g + key_vars.k));
    key_vars.a2 = key_vars.g * key_vars.a1;
    key_vars.a3 = key_vars.g * key_vars.a2;
}

void DynamicStateVariableFilter::update_post_filter_variables()
{
    Coefficients& o = output_vars;
    o.a0 = max_of(scaled_gain_linear, kKindaSmallNumber);
    if (filter_type != DynamicFilterType::Bell) {
        o.g = key_vars.g / sqrt_of(o.a0);
        o.k = one_over_q;
    } else {
        o.g = key_vars.g;
        o.k = one_over_q / (o.a0);
    }
    o.a1 = 1.f / (1 + o.g * (o.g + o.k));
    o.a2 = o.g * o.a1;
    o.a3 = o.g * o.a2;
    switch (filter_type) {
    default:
    case DynamicFilterType::Bell:
        o.m0 = 1.f;
        o.m1 = o.k * (o.a0 * o.a0 - 1.f);
        o.m2 = o.a0 * o.a0 - 1.f;
        break;
    case DynamicFilterType::LowShelf:
        o.m0 = 1.f;
        o.m1 = o.k * (o.a0 - 1.f);
        o.m2 = o.a0 * o.a0 - 1.f;
        break;
    case DynamicFilterType::HighShelf:
        o.m0 = o.a0 * o.a0;
        o.m1 = o.k * (1.f - o.a0) * o.a0;
        o.m2 = 1.f - (o.a0 * o.a0);
        break;
    }
}

float DynamicStateVariableFilter::calculate_gain(float key_envelope) const
{
    const float env_db = convert_to_decibels(key_envelope);
    float dynamic_gain = 0.f;
    if (env_db > threshold_db - half_knee) {
        float slope = slope_factor;
        if (half_knee > 0.0f && env_db < threshold_db + half_knee) {
            const float x0 = threshold_db - half_knee;
            const float x1 = min_of(threshold_db + half_knee, 0.0f);
            const float y0 = 0.0f;
            const float y1 = slope;
            float denominator0 = x0 - x1;
            if (abs_of(denominator0) < kSmallNumber) denominator0 = kSmallNumber;
            float denominator1 = x1 - x0;
            if (abs_of(denominator1) < kSmallNumber) denominator1 = kSmallNumber;
            slope = (env_db - x1) / denominator0 * y0 + (env_db - x0) / denominator1 * y1;
        }
        dynamic_gain = min_of(slope * (threshold_db - env_db), 0.f);
        const float sign = -dynamic_range_db > 0.f ? 1.f : (-dynamic_range_db < 0.f ? -1.f : 0.f);
        dynamic_gain = max_of(dynamic_gain, -abs_of(dynamic_range_db)) * sign;
    }
    return convert_to_linear(0.5f * (gain_db + dynamic_gain));
}

void DynamicStateVariableFilter::process_audio(const float* in, float* out, const float* key, int32_t num_samples)
{
    if (!key) key = in;
    if (needs_update) {
        update_pre_filter_variables();
        update_post_filter_variables();
        needs_update = 0;
    }
    const int32_t block = kControlBlockFrames * num_channels;
    for (int32_t start = 0; start < num_samples; start += block) {
        const int32_t end = min_of(start + block, num_samples);
        float envelope_value = 0.f;
        for (int32_t i = start; i < end; i += num_channels) {
            float mono = 0.f;
            for (int32_t c = 0; c < num_channels; ++c) mono += key[i + c];
            key_state.process_sample(key_vars, mono);
            const float detect = filter_type == DynamicFilterType::LowShelf ? key_state.v2
                : filter_type == DynamicFilterType::HighShelf ? (key_vars.k * key_state.v1) - key_state.v2
                : key_state.v1;
            envelope_value = envelope.process_sample(detect);
        }
        scaled_gain_linear = calculate_gain(envelope_value);
        update_post_filter_variables();

        const Coefficients& o = output_vars;
        for (int32_t i = start; i < end; i += num_channels) {
            for (int32_t c = 0; c < num_channels; ++c) {
                const float x = in[i + c];
                State& s = state[c];
                s.process_sample(o, x);
                switch (filter_type) {
                default:
                case DynamicFilterType::Bell: out[i + c] = x + (o.m1 * s.v1); break;
                case DynamicFilterType::LowShelf: out[i + c] = x + (o.m1 * s.v1) + (o.m2 * s.v2); break;
                case DynamicFilterType::HighShelf: out[i + c] = (o.m0 * x) + (o.m1 * s.v1) + (o.m2 * s.v2); break;
                }
            }
        }
    }
}

void DynamicStateVariableFilter::set_frequency(float in)
{
    if (!is_nearly_equal(frequency, in)) {
        frequency = clamp_of(in, kMinFilterFrequency, (sample_rate * 0.5f) - 1.0f);
        key_vars.g = amath::tan(kPi * frequency * (1.f / sample_rate));
        needs_update = 1;
    }
}

void DynamicStateVariableFilter::set_q(float in)
{
    if (!is_nearly_equal(in, q)) {
        q = clamp_of(in, kKindaSmallNumber, 50.f);
        one_over_q = 1.f / q;
        needs_update = 1;
    }
}

void DynamicStateVariableFilter::set_gain(float in)
{
    if (!is_nearly_equal(gain_db, in)) {
        gain_db = clamp_of(in, kMinVolumeDb, -kMinVolumeDb);
        needs_update = 1;
    }
}

void DynamicStateVariableFilter::set_filter_type(DynamicFilterType in)
{
    if (filter_type != in) {
        needs_update = 1;
        filter_type = in;
    }
}

void DynamicStateVariableFilter::set_threshold(float db) { threshold_db = clamp_of(db, kMinVolumeDb, 0.f); }
void DynamicStateVariableFilter::set_dynamic_range(float db)
{
    dynamic_range_db = clamp_of(db, kMinVolumeDb, -kMinVolumeDb);
}
void DynamicStateVariableFilter::set_ratio(float in)
{
    ratio = clamp_of(in, 1.f + kKindaSmallNumber, 100.f);
    slope_factor = 1.0f - 1.0f / ratio;
}
void DynamicStateVariableFilter::set_knee(float in)
{
    knee = clamp_of(in, 0.f, -kMinVolumeDb);
    half_knee = knee * 0.5f;
}

} // namespace dsp
} // namespace ag
} // namespace ages
