// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DynamicsProcessor.h
//           Engine/Source/Runtime/SignalProcessing/Private/DynamicsProcessor.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see dynamics_processor.hpp.
#include "epic/dsp/dynamics_processor.hpp"

#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {
constexpr float kUpwardsCompressionMaxGain = 36.0f;
} // namespace

void DynamicsProcessor::init(Carver& carver, float in_sample_rate, int32_t channels)
{
    processing_mode = DynamicsMode::Compressor;
    link_mode = DynamicsLinkMode::Disabled;
    peak_mode = PeakMode::Peak;
    slope_factor = 0.0f;
    lookahead_msec = 10.0f;
    attack_msec = 20.0f;
    release_msec = 1000.0f;
    threshold_db = -6.0f;
    ratio = 1.0f;
    half_knee_db = 5.0f;
    input_gain = 1.0f;
    output_gain = 1.0f;
    key_gain = 1.0f;
    is_analog = 1;
    key_audition = 0;
    key_low_shelf_enabled = 0;
    key_high_shelf_enabled = 0;
    knee_x0 = knee_x1 = knee_y0 = knee_y1 = 0.0f;
    sample_rate = in_sample_rate;
    calculate_slope();

    num_channels = clamp_of(channels, (int32_t)1, kMaxDynamicsChannels);
    const int32_t max_frames = max_of((int32_t)1, ceil_to_int(kMaxLookaheadMsec * sample_rate / 1000.0f));
    for (int32_t c = 0; c < num_channels; ++c) lookahead[c].init(carver, max_frames, num_delay_frames());
    num_key_channels = 0;
    input_low_shelf.num_channels = 0;
    input_high_shelf.num_channels = 0;
    set_key_num_channels(num_channels);
}

void DynamicsProcessor::init_follower(int32_t channel)
{
    followers[channel].init(sample_rate, attack_msec, release_msec, peak_mode, is_analog != 0);
}

void DynamicsProcessor::set_key_num_channels(int32_t channels)
{
    channels = clamp_of(channels, (int32_t)1, kMaxDynamicsChannels);
    if (channels != num_key_channels) {
        num_key_channels = channels;
        for (int32_t c = 0; c < channels; ++c) init_follower(c);
    }
    if (channels != input_low_shelf.num_channels)
        input_low_shelf.init(sample_rate, channels, BiquadFilterType::LowShelf);
    if (channels != input_high_shelf.num_channels)
        input_high_shelf.init(sample_rate, channels, BiquadFilterType::HighShelf);
}

void DynamicsProcessor::set_lookahead_msec(float msec)
{
    lookahead_msec = min_of(msec, kMaxLookaheadMsec);
    const int32_t frames = num_delay_frames();
    for (int32_t c = 0; c < num_channels; ++c) lookahead[c].set_delay_length_samples(frames);
}

void DynamicsProcessor::set_attack_time(float msec)
{
    attack_msec = msec;
    for (int32_t c = 0; c < num_key_channels; ++c) followers[c].set_attack_time(msec);
}

void DynamicsProcessor::set_release_time(float msec)
{
    release_msec = msec;
    for (int32_t c = 0; c < num_key_channels; ++c) followers[c].set_release_time(msec);
}

void DynamicsProcessor::set_threshold(float db)
{
    threshold_db = db;
    calculate_knee();
}

void DynamicsProcessor::set_ratio(float in_ratio)
{
    ratio = max_of(in_ratio, kSmallNumber);
    calculate_slope();
}

void DynamicsProcessor::set_knee_bandwidth(float db)
{
    half_knee_db = 0.5f * db;
    calculate_knee();
}

void DynamicsProcessor::set_analog_mode(bool analog)
{
    is_analog = analog ? 1 : 0;
    for (int32_t c = 0; c < num_key_channels; ++c) followers[c].set_analog(analog);
}

void DynamicsProcessor::set_peak_mode(PeakMode mode)
{
    peak_mode = mode;
    for (int32_t c = 0; c < num_key_channels; ++c) followers[c].set_mode(mode);
}

void DynamicsProcessor::set_processing_mode(DynamicsMode mode)
{
    processing_mode = mode;
    calculate_slope();
}

int32_t DynamicsProcessor::num_delay_frames() const
{
    return max_of((int32_t)0, ceil_to_int(lookahead_msec * sample_rate / 1000.0f));
}

void DynamicsProcessor::calculate_slope()
{
    switch (processing_mode) {
    default:
    case DynamicsMode::UpwardsCompressor:
    case DynamicsMode::Compressor: slope_factor = 1.0f - 1.0f / ratio; break;
    case DynamicsMode::Limiter: slope_factor = 1.0f; break;
    case DynamicsMode::Expander: slope_factor = 1.0f / ratio - 1.0f; break;
    case DynamicsMode::Gate: slope_factor = -1.0f; break;
    }
    calculate_knee();
}

void DynamicsProcessor::calculate_knee()
{
    knee_x0 = threshold_db - half_knee_db;
    knee_x1 = min_of(threshold_db + half_knee_db, 0.0f);
    knee_y0 = 0.0f;
    knee_y1 = slope_factor;
    denominator_0_minus_1 = knee_x0 - knee_x1;
    if (abs_of(denominator_0_minus_1) < kSmallNumber) denominator_0_minus_1 = kSmallNumber;
    denominator_1_minus_0 = knee_x1 - knee_x0;
    if (abs_of(denominator_1_minus_0) < kSmallNumber) denominator_1_minus_0 = kSmallNumber;
}

float DynamicsProcessor::gain_db_for(float envelope_db) const
{
    float slope = slope_factor;
    const bool in_knee = processing_mode == DynamicsMode::UpwardsCompressor
        ? half_knee_db >= 0.0f && envelope_db < (threshold_db - half_knee_db)
            && envelope_db > (threshold_db + half_knee_db)
        : half_knee_db >= 0.0f && envelope_db > (threshold_db - half_knee_db)
            && envelope_db < (threshold_db + half_knee_db);
    if (in_knee) {
        float lagrangian = (envelope_db - knee_x1) / denominator_0_minus_1;
        slope = lagrangian * knee_y0;
        lagrangian = (envelope_db - knee_x0) / denominator_1_minus_0;
        slope += lagrangian * knee_y1;
    }
    return slope * (threshold_db - envelope_db);
}

void DynamicsProcessor::compute_gains(float* values, int32_t num) const
{
    for (int32_t i = 0; i < num; ++i) {
        float gain_db = gain_db_for(values[i]);
        if (processing_mode == DynamicsMode::UpwardsCompressor) {
            gain_db = clamp_of(gain_db, 0.f, kUpwardsCompressionMaxGain);
            values[i] = convert_to_linear(gain_db);
        } else {
            values[i] = gain_db > -kSmallNumber ? 1.0f : convert_to_linear(gain_db);
        }
    }
}

void DynamicsProcessor::process_audio(void* base, const float* const* in, int32_t num_frames, float* const* out,
                                      const float* const* keys, float* const* out_envelopes)
{
    if (num_key_channels > num_channels) set_key_num_channels(num_channels);
    if (num_frames <= 0) return;

    // The key goes through the shelves into the output buffers, used as scratch.
    const float* sources[kMaxDynamicsChannels];
    for (int32_t c = 0; c < num_key_channels; ++c) sources[c] = keys ? keys[c] : in[c];
    bool filtered = false;
    if (key_low_shelf_enabled) {
        input_low_shelf.process_audio_planar(sources, num_frames, out);
        for (int32_t c = 0; c < num_key_channels; ++c) sources[c] = out[c];
        filtered = true;
    }
    if (key_high_shelf_enabled) {
        input_high_shelf.process_audio_planar(sources, num_frames, out);
        for (int32_t c = 0; c < num_key_channels; ++c) sources[c] = out[c];
        filtered = true;
    }

    float detector_gain = input_gain;
    if (keys && keys != in) detector_gain *= key_gain;

    if (key_audition) {
        if (!filtered)
            for (int32_t c = 0; c < num_key_channels; ++c)
                for (int32_t i = 0; i < num_frames; ++i) out[c][i] = sources[c][i];
        for (int32_t c = num_key_channels; c < num_channels; ++c)
            for (int32_t i = 0; i < num_frames; ++i) out[c][i] = 0.f;
        return;
    }

    for (int32_t c = 0; c < num_key_channels; ++c) {
        array_multiply_by_constant(sources[c], num_frames, detector_gain, out[c]);
        followers[c].process_buffer(out[c], num_frames, out_envelopes[c]);
    }

    int32_t num_gain_channels = 1;
    if (link_mode == DynamicsLinkMode::Average || link_mode == DynamicsLinkMode::Peak) {
        for (int32_t c = 1; c < num_key_channels; ++c) {
            if (link_mode == DynamicsLinkMode::Average)
                array_sum(out_envelopes[c], out_envelopes[0], out_envelopes[0], num_frames);
            else
                array_max(out_envelopes[c], out_envelopes[0], out_envelopes[0], num_frames);
        }
        if (link_mode == DynamicsLinkMode::Average)
            array_multiply_by_constant(out_envelopes[0], num_frames, 1.0f / (float)num_key_channels, out_envelopes[0]);
        array_magnitude_to_decibel_in_place(out_envelopes[0], num_frames, -96.0f);
        compute_gains(out_envelopes[0], num_frames);
    } else {
        for (int32_t c = 0; c < num_key_channels; ++c) {
            array_magnitude_to_decibel_in_place(out_envelopes[c], num_frames, -96.0f);
            compute_gains(out_envelopes[c], num_frames);
        }
        num_gain_channels = num_key_channels;
    }

    const float output_and_input_gain = output_gain * input_gain;
    for (int32_t c = 0; c < num_channels; ++c) {
        lookahead[c].process_audio(base, in[c], out[c], num_frames);
        array_multiply_in_place(out_envelopes[c % num_gain_channels], out[c], num_frames);
        array_multiply_by_constant_in_place(out[c], num_frames, output_and_input_gain);
    }
}

void DynamicsProcessor::process_audio(void* base, const float* in, int32_t num_samples, float* out, const float* key,
                                      float* out_envelope)
{
    constexpr int32_t kSubbufferSamples = kMaxDynamicsChannels * 32;
    float input_work[kSubbufferSamples];
    float output_work[kSubbufferSamples];
    float key_work[kSubbufferSamples];
    float envelope_work[kSubbufferSamples];
    float* inputs[kMaxDynamicsChannels];
    float* outputs[kMaxDynamicsChannels];
    float* keys[kMaxDynamicsChannels];
    float* envelopes[kMaxDynamicsChannels];

    const int32_t frames = num_samples / num_channels;
    const int32_t subframes = kSubbufferSamples / max_of(num_channels, num_key_channels);
    for (int32_t c = 0; c < kMaxDynamicsChannels; ++c) {
        const int32_t offset = c * subframes < kSubbufferSamples ? c * subframes : 0;
        inputs[c] = &input_work[offset];
        outputs[c] = &output_work[offset];
        keys[c] = &key_work[offset];
        envelopes[c] = &envelope_work[offset];
    }

    for (int32_t at = 0; at < frames; at += subframes) {
        const int32_t n = min_of(subframes, frames - at);
        array_deinterleave(in + (int64_t)at * num_channels, inputs, n, num_channels);
        if (key) array_deinterleave(key + (int64_t)at * num_key_channels, keys, n, num_key_channels);
        for (int32_t c = 0; c < num_channels; ++c)
            for (int32_t i = 0; i < n; ++i) envelopes[c][i] = 0.f;
        process_audio(base, inputs, n, outputs, key ? keys : nullptr, envelopes);
        if (out_envelope)
            array_interleave(envelopes, out_envelope + (int64_t)at * num_channels, n, num_channels);
        array_interleave(outputs, out + (int64_t)at * num_channels, n, num_channels);
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
