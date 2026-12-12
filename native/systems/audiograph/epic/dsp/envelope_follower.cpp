// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/EnvelopeFollower.h
//           Engine/Source/Runtime/SignalProcessing/Private/EnvelopeFollower.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see envelope_follower.hpp.
#include "epic/dsp/envelope_follower.hpp"

#include "epic/dsp/array_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

constexpr float kAnalogTimeConstant = 1.00239343f;
constexpr float kDigitalTimeConstant = 4.60517019f;

constexpr uint32_t kTruePeakPhases = 4;
constexpr float kTruePeakCoefficients[] = {
    +0.0017089843750f, -0.0291748046875f, -0.0189208984375f, -0.0083007812500f,
    +0.0109863281250f, +0.0292968750000f, +0.0330810546875f, +0.0148925781250f,
    -0.0196533203125f, -0.0517578125000f, -0.0582275390625f, -0.0266113281250f,
    +0.0332031250000f, +0.0891113281250f, +0.1015625000000f, +0.0476074218750f,
    -0.0594482421875f, -0.1665039062500f, -0.2003173828125f, -0.1022949218750f,
    +0.1373291015625f, +0.4650878906250f, +0.7797851562500f, +0.9721679687500f,
    +0.9721679687500f, +0.7797851562500f, +0.4650878906250f, +0.1373291015625f,
    -0.1022949218750f, -0.2003173828125f, -0.1665039062500f, -0.0594482421875f,
    +0.0476074218750f, +0.1015625000000f, +0.0891113281250f, +0.0332031250000f,
    -0.0266113281250f, -0.0582275390625f, -0.0517578125000f, -0.0196533203125f,
    +0.0148925781250f, +0.0330810546875f, +0.0292968750000f, +0.0109863281250f,
    -0.0083007812500f, -0.0189208984375f, -0.0291748046875f, +0.0017089843750f,
};
constexpr uint32_t kTruePeakCoefficientCount = sizeof kTruePeakCoefficients / sizeof kTruePeakCoefficients[0];

} // namespace

// ---- attack / release --------------------------------------------------------------
void AttackRelease::init(float in_sample_rate, float in_attack_msec, float in_release_msec, bool is_analog)
{
    sample_rate = in_sample_rate > 0.f ? in_sample_rate : 48000.f;
    analog = is_analog ? 1 : 0;
    set_attack_time(in_attack_msec);
    set_release_time(in_release_msec);
}

float AttackRelease::coefficient(float msec) const
{
    if (!(msec > 0.f)) return 0.f;
    const float time_constant = analog ? kAnalogTimeConstant : kDigitalTimeConstant;
    return amath::exp(-1000.0f * time_constant / (msec * sample_rate));
}

void AttackRelease::set_analog(bool is_analog)
{
    analog = is_analog ? 1 : 0;
    set_attack_time(attack_msec);
    set_release_time(release_msec);
}

void AttackRelease::set_attack_time(float msec)
{
    attack_msec = msec;
    attack_samples = coefficient(msec);
}

void AttackRelease::set_release_time(float msec)
{
    release_msec = msec;
    release_samples = coefficient(msec);
}

// ---- one channel -------------------------------------------------------------------
void InlineEnvelopeFollower::init(float in_sample_rate, float in_attack_msec, float in_release_msec, PeakMode in_mode,
                                  bool is_analog, float window_msec)
{
    AttackRelease::init(in_sample_rate, in_attack_msec, in_release_msec, is_analog);
    value = 0.f;
    mode = PeakMode::Peak;
    analysis_value = 0.f;
    analysis_window_msec = 5.f;
    analysis_alpha = 0.f;
    analysis_beta = 1.f;
    set_mode(in_mode);
    set_analysis_window(window_msec);
}

void InlineEnvelopeFollower::set_mode(PeakMode in_mode)
{
    if (in_mode != PeakMode::TruePeak) mode = in_mode;
}

void InlineEnvelopeFollower::set_analysis_window(float window_msec)
{
    if (!(window_msec > 0.f)) return;
    analysis_window_msec = window_msec;
    analysis_alpha = amath::exp(-1000.f / (sample_rate * window_msec));
    analysis_beta = 1.f - analysis_alpha;
}

float InlineEnvelopeFollower::normalise(float input)
{
    if (mode == PeakMode::MeanSquared || mode == PeakMode::RootMeanSquared) {
        const float squared = input * input;
        analysis_value = analysis_beta * squared + analysis_alpha * analysis_value;
        return mode == PeakMode::MeanSquared ? analysis_value : sqrt_of(analysis_value);
    }
    return abs_of(input);
}

float InlineEnvelopeFollower::process_sample(float input)
{
    value = smooth(normalise(input), value);
    return value;
}

void InlineEnvelopeFollower::process_buffer(const float* in, int32_t num, float* out)
{
    for (int32_t i = 0; i < num; ++i) out[i] = process_sample(in[i]);
}

// ---- interleaved -------------------------------------------------------------------
void EnvelopeFollower::init(const EnvelopeFollowerParams& params)
{
    num_channels = clamp_of(params.num_channels, (int32_t)1, kMaxEnvelopeChannels);
    mode = params.mode;
    smoother.init(params.sample_rate, params.attack_msec, params.release_msec, params.is_analog);
    mean_squared_alpha = 0.f;
    mean_squared_beta = 1.f;
    if (params.analysis_window_msec > 0.f) {
        mean_squared_alpha = amath::exp(-1000.f / (smoother.sample_rate * params.analysis_window_msec));
        mean_squared_beta = 1.f - mean_squared_alpha;
    }
    reset();
}

void EnvelopeFollower::reset()
{
    for (int32_t c = 0; c < kMaxEnvelopeChannels; ++c) {
        envelope[c] = 0.f;
        mean_squared[c] = 0.f;
    }
    reset_true_peak();
}

void EnvelopeFollower::reset_true_peak()
{
    for (int32_t c = 0; c < kMaxEnvelopeChannels; ++c)
        for (int32_t i = 0; i < kTruePeakHistory; ++i) true_peak_history[c][i] = 0.f;
    history_position = 0;
}

void EnvelopeFollower::set_mode(PeakMode in_mode)
{
    // 5.9 empties the true-peak history when the follower enters or leaves that mode.
    if ((mode == PeakMode::TruePeak) != (in_mode == PeakMode::TruePeak)) reset_true_peak();
    mode = in_mode;
}

void EnvelopeFollower::detect(const float* in, int32_t num_frames, float* out)
{
    const int32_t num = num_frames * num_channels;
    if (mode == PeakMode::Peak) {
        array_abs(in, out, num);
        return;
    }
    if (mode == PeakMode::TruePeak) {
        constexpr uint32_t mask = (uint32_t)kTruePeakHistory - 1;
        uint32_t previous = history_position;
        for (int32_t c = 0; c < num_channels; ++c) {
            float* history = true_peak_history[c];
            previous = history_position;
            for (int32_t i = c; i < num; i += num_channels) {
                const float input = in[i];
                float sum[kTruePeakPhases];
                for (uint32_t p = 0; p < kTruePeakPhases; ++p) sum[p] = input * kTruePeakCoefficients[p];
                uint32_t read = previous;
                for (uint32_t k = kTruePeakPhases; k < kTruePeakCoefficientCount; k += kTruePeakPhases) {
                    const float past = history[read];
                    for (uint32_t p = 0; p < kTruePeakPhases; ++p) sum[p] = past * kTruePeakCoefficients[k + p] + sum[p];
                    read = (read - 1) & mask;
                }
                float peak = abs_of(input);
                for (uint32_t p = 0; p < kTruePeakPhases; ++p) peak = max_of(peak, abs_of(sum[p]));
                out[i] = peak;
                previous = (previous + 1) & mask;
                history[previous] = input;
            }
        }
        history_position = previous;
        return;
    }
    // Mean squared, with its root for RootMeanSquared.
    for (int32_t i = 0; i < num; ++i) {
        const int32_t c = i % num_channels;
        const float squared = in[i] * in[i];
        mean_squared[c] = mean_squared_beta * squared + mean_squared_alpha * mean_squared[c];
        out[i] = mean_squared[c];
    }
    if (mode == PeakMode::RootMeanSquared) array_sqrt_in_place(out, num);
}

void EnvelopeFollower::process_audio(const float* in, int32_t num_frames, float* out)
{
    if (num_frames <= 0) return;
    detect(in, num_frames, out);
    const int32_t num = num_frames * num_channels;
    for (int32_t i = 0; i < num; ++i) {
        const int32_t c = i % num_channels;
        envelope[c] = smoother.smooth(out[i], envelope[c]);
        out[i] = envelope[c];
    }
}

} // namespace dsp
} // namespace ag
} // namespace ages
