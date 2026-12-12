// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/DynamicsProcessor.h
//           Engine/Source/Runtime/SignalProcessing/Private/DynamicsProcessor.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Plain struct with up to 8 channels; the lookahead lines are carved at init
//    for the 100 ms maximum. The channel count is fixed at init.
//  - Block processing only (the nodes use no per-frame processing).
//  - Stack scratch for the interleaved form, as in 5.9.
#ifndef AGES_AG_EPIC_DSP_DYNAMICS_PROCESSOR_HPP
#define AGES_AG_EPIC_DSP_DYNAMICS_PROCESSOR_HPP

#include <stdint.h>

#include "epic/dsp/envelope_follower.hpp"
#include "epic/dsp/filter.hpp"
#include "epic/dsp/integer_delay.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

constexpr int32_t kMaxDynamicsChannels = 8;
constexpr float kMaxLookaheadMsec = 100.0f;

enum class DynamicsMode : int32_t { Compressor, Limiter, Expander, Gate, UpwardsCompressor };
enum class DynamicsLinkMode : int32_t { Disabled, Average, Peak };

struct DynamicsProcessor {
    BiquadFilter input_low_shelf;
    BiquadFilter input_high_shelf;
    IntegerDelay lookahead[kMaxDynamicsChannels];
    InlineEnvelopeFollower followers[kMaxDynamicsChannels];
    DynamicsMode processing_mode;
    DynamicsLinkMode link_mode;
    PeakMode peak_mode;
    float slope_factor;
    float lookahead_msec;
    float attack_msec;
    float release_msec;
    float threshold_db;
    float ratio;
    float half_knee_db;
    float input_gain;
    float output_gain;
    float key_gain;
    float sample_rate;
    float knee_x0, knee_x1, knee_y0, knee_y1;
    float denominator_0_minus_1;
    float denominator_1_minus_0;
    int32_t num_channels;
    int32_t num_key_channels;
    int32_t is_analog;
    int32_t key_audition;
    int32_t key_low_shelf_enabled;
    int32_t key_high_shelf_enabled;

    void init(Carver& carver, float in_sample_rate, int32_t channels);

    void set_lookahead_msec(float msec);
    void set_attack_time(float msec);
    void set_release_time(float msec);
    void set_threshold(float db);
    void set_ratio(float in_ratio);
    void set_knee_bandwidth(float db);
    void set_input_gain(float db) { input_gain = convert_to_linear(db); }
    void set_output_gain(float db) { output_gain = convert_to_linear(db); }
    void set_key_gain(float db) { key_gain = convert_to_linear(db); }
    void set_key_audition(bool enabled) { key_audition = enabled ? 1 : 0; }
    void set_key_num_channels(int32_t channels); // restarts the detectors if it changes
    void set_channel_link_mode(DynamicsLinkMode mode) { link_mode = mode; }
    void set_analog_mode(bool analog);
    void set_peak_mode(PeakMode mode);
    void set_processing_mode(DynamicsMode mode);

    // Planar. `out_envelopes` receives the gain per detector channel (needed even
    // if unused); `keys` null means the input is the key. Outputs must not
    // overlap the inputs.
    void process_audio(void* base, const float* const* in, int32_t num_frames, float* const* out,
                       const float* const* keys, float* const* out_envelopes);
    // Interleaved; `out` may equal `in`.
    void process_audio(void* base, const float* in, int32_t num_samples, float* out, const float* key = nullptr,
                       float* out_envelope = nullptr);

private:
    int32_t num_delay_frames() const;
    void calculate_slope();
    void calculate_knee();
    float gain_db_for(float envelope_db) const;
    void compute_gains(float* envelope_db_to_gain, int32_t num) const;
    void init_follower(int32_t channel);
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
