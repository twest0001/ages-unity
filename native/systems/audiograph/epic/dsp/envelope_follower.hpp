// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/EnvelopeFollower.h
//           Engine/Source/Runtime/SignalProcessing/Private/EnvelopeFollower.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain structs; per-channel state is fixed at 8 channels. FAttackRelease is
//    a base struct; its smoother is part of EnvelopeFollower.
//  - No work buffer: the detector writes into the output, which is then smoothed
//    in place.
//  - The true-peak interpolator is scalar (same four phases and order).
//  - FMath::Exp -> amath::exp. FMeanSquaredFIR is not ported (no node uses it).
#ifndef AGES_AG_EPIC_DSP_ENVELOPE_FOLLOWER_HPP
#define AGES_AG_EPIC_DSP_ENVELOPE_FOLLOWER_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxEnvelopeChannels = 8;

enum class PeakMode : int32_t { MeanSquared, RootMeanSquared, Peak, TruePeak };

// Attack and release as one-pole coefficients.
struct AttackRelease {
    float sample_rate;
    float attack_samples;
    float attack_msec;
    float release_samples;
    float release_msec;
    int32_t analog;

    void init(float in_sample_rate, float in_attack_msec, float in_release_msec, bool is_analog);
    void set_analog(bool is_analog);
    void set_attack_time(float msec);
    void set_release_time(float msec);
    float smooth(float input, float prior) const
    {
        const float difference = prior - input;
        return prior <= input ? (attack_samples * difference) + input : (release_samples * difference) + input;
    }

private:
    float coefficient(float msec) const;
};

// One channel, sample by sample (the dynamics processor's detector). TruePeak is
// not available here and reads as Peak.
struct InlineEnvelopeFollower : AttackRelease {
    float value;
    PeakMode mode;
    float analysis_value;
    float analysis_window_msec;
    float analysis_alpha;
    float analysis_beta;

    void init(float in_sample_rate, float in_attack_msec, float in_release_msec, PeakMode in_mode, bool is_analog,
              float window_msec = 5.f);
    void set_mode(PeakMode in_mode);
    void set_analysis_window(float window_msec);
    float process_sample(float input);
    void process_buffer(const float* in, int32_t num, float* out); // out must not be in
    void reset() { value = 0.f; }

private:
    float normalise(float input);
};

struct EnvelopeFollowerParams {
    float sample_rate = 48000.f;
    int32_t num_channels = 1;
    float attack_msec = 10.0f;
    float release_msec = 100.0f;
    PeakMode mode = PeakMode::Peak;
    bool is_analog = true;
    float analysis_window_msec = 5.f;
};

// Interleaved multichannel follower (the envelope follower node).
struct EnvelopeFollower {
    static constexpr int32_t kTruePeakHistory = 16;

    AttackRelease smoother;
    float envelope[kMaxEnvelopeChannels]; // the smoothed values after the last block
    float mean_squared_alpha;
    float mean_squared_beta;
    float mean_squared[kMaxEnvelopeChannels];
    float true_peak_history[kMaxEnvelopeChannels][kTruePeakHistory];
    uint32_t history_position;
    int32_t num_channels;
    PeakMode mode;

    void init(const EnvelopeFollowerParams& params);
    void set_analog(bool is_analog) { smoother.set_analog(is_analog); }
    void set_attack_time(float msec) { smoother.set_attack_time(msec); }
    void set_release_time(float msec) { smoother.set_release_time(msec); }
    void set_mode(PeakMode in_mode);
    // `out` receives num_frames * num_channels values and may equal `in`.
    void process_audio(const float* in, int32_t num_frames, float* out);
    void reset();

private:
    void reset_true_peak();
    void detect(const float* in, int32_t num_frames, float* out);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
