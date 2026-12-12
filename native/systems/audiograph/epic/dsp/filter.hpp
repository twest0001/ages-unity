// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Filter.h
//           Engine/Source/Runtime/SignalProcessing/Private/Filter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - IFilter is the plain base struct FilterBase: no virtual functions, no
//    modulation matrix, no voice id. Its constructor defaults are set by init().
//  - Per-channel arrays are fixed at kMaxFilterChannels, so no allocation.
//  - FMath::Sin / Cos / Tan / Pow / Sinh -> amath and dsp::sinh_of.
//  - The response-plotting functions (ArrayCalculateResponseInPlace) are not
//    ported; no graph node uses them.
//  - BiquadFilter::process_audio runs each channel with its state in locals (the
//    same arithmetic in the same order), so the output stores do not force the
//    state through memory every sample.
#ifndef AGES_AG_EPIC_DSP_FILTER_HPP
#define AGES_AG_EPIC_DSP_FILTER_HPP

#include <stdint.h>

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxFilterChannels = 8;

enum class BiquadFilterType : int32_t {
    Lowpass,
    Highpass,
    Bandpass,
    Notch,
    ParametricEq,
    LowShelf,
    HighShelf,
    AllPass,
    ButterworthLowPass,
    ButterworthHighPass,
};

struct BiquadState {
    float x_z1, x_z2, y_z1, y_z2;
};

struct BiquadFilter {
    float a0, a1, a2, b1, b2; // shared by all channels
    BiquadState state[kMaxFilterChannels];
    float sample_rate;
    float frequency;
    float bandwidth;
    float gain_db;
    BiquadFilterType filter_type;
    int32_t num_channels;
    int32_t enabled;

    void init(float in_sample_rate, int32_t channels, BiquadFilterType type, float cutoff_hz = 20000.0f,
              float in_bandwidth = 2.0f, float in_gain_db = 0.0f);
    void reset();
    void process_audio_frame(const float* in, float* out);
    // `num` counts samples, interleaved when there is more than one channel.
    void process_audio(const float* in, int32_t num, float* out);
    void process_audio_planar(const float* const* in, int32_t num_frames, float* const* out);
    void set_params(BiquadFilterType type, float cutoff_hz, float in_bandwidth, float in_gain_db);
    void set_type(BiquadFilterType type);
    void set_frequency(float cutoff_hz);
    void set_bandwidth(float in_bandwidth);
    void set_gain_db(float in_gain_db);
    void set_enabled(bool in_enabled) { enabled = in_enabled ? 1 : 0; }

private:
    float clamp_cutoff_frequency(float cutoff_hz) const;
    float process_channel(int32_t channel, float x);
    void calculate_coefficients();
};

enum class FilterType : int32_t { LowPass, HighPass, BandPass, BandStop };

struct FilterBase {
    float sample_rate;
    int32_t num_channels;
    float frequency;
    float base_frequency;
    float mod_frequency;
    float external_mod_frequency;
    float q;
    float mod_q;
    float base_q;
    float external_mod_q;
    FilterType filter_type;
    int32_t changed;

    void set_frequency(float cutoff_hz);
    void set_frequency_mod(float semitones);
    void set_q(float in_q);
    void set_q_mod(float in_mod_q);
    void set_filter_type(FilterType type) { filter_type = type; }
    void update();
    float g_coefficient() const;

protected:
    void init_base(float in_sample_rate, int32_t channels);
    void reset_base();
};

struct OnePoleFilter : FilterBase {
    float a0;
    float z1[kMaxFilterChannels];

    void init(float in_sample_rate, int32_t channels);
    void reset();
    void update();
    void set_coefficient(float coefficient) { a0 = coefficient; }
    float coefficient() const { return a0; }
    float channel_state(int32_t channel) const { return z1[channel]; }
    void process_audio_frame(const float* in, float* out);
    void process_audio(const float* in, int32_t num, float* out);
};

struct StateVariableFilter : FilterBase {
    float input_scale;
    float a0;
    float feedback;
    float band_stop_param;
    float z1_1[kMaxFilterChannels];
    float z1_2[kMaxFilterChannels];

    void init(float in_sample_rate, int32_t channels);
    void reset();
    void update();
    void set_band_stop_control(float band_stop);
    void process_audio(const float* in, int32_t num, float* out);
    void process_audio(const float* in, int32_t num, float* lpf, float* hpf, float* bpf, float* bsf);

private:
    void tick(int32_t channel, float x, float& lpf, float& hpf, float& bpf, float& bsf);
};

struct LadderFilter : FilterBase {
    OnePoleFilter one_pole[4];
    float k;
    float gamma;
    float alpha;
    float beta[4];
    float factors[5];
    float pass_band_gain_compensation;

    void init(float in_sample_rate, int32_t channels);
    void reset();
    void update();
    void set_q(float in_q); // sets the resonance feedback K
    void set_pass_band_gain_compensation(float value) { pass_band_gain_compensation = value; }
    void process_audio(const float* in, int32_t num, float* out);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
