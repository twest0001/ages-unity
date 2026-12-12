// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundCompressorNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundLimiterNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundEnvelopeFollowerNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Public/MetasoundEnvelopeFollowerTypes.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundDynamicFilterNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The compressor, limiter, envelope follower and dynamic filter operators as
//    op functions over a POD state; reset rebuilds the state.
//  - "Sidechain is connected" comes from OpCreate::bound_inputs.
//  - The compressor applies Analog Mode (the 5.9 node reads it and never passes
//    it on). Its default is the processor's default.
//  - The envelope follower writes zeros in every block while disabled.
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/dynamic_state_variable_filter.hpp"
#include "epic/dsp/dynamics_processor.hpp"
#include "epic/dsp/envelope_follower.hpp"
#include "epic/dsp/integer_delay.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr char kPeakModeEnum[] = "ages.enum.envelope_peak_mode";
constexpr EnumEntryDesc kPeakModes[] = {
    {1, 0, "MeanSquared", "MS"},
    {2, 0, "RootMeanSquared", "RMS"},
    {0, 0, "Peak", "Peak"},
};
constexpr int32_t kPeakModePeak = 0;
constexpr int32_t kPeakModeMeanSquared = 1;

constexpr char kKneeEnum[] = "ages.enum.limiter_knee_mode";
constexpr EnumEntryDesc kKnees[] = {
    {0, 0, "Hard", "Hard"},
    {1, 0, "Soft", "Soft"},
};

constexpr char kDynamicTypeEnum[] = "ages.enum.dynamic_filter_type";
constexpr EnumEntryDesc kDynamicTypes[] = {
    {0, 0, "Bell", "Bell"},
    {1, 0, "LowShelf", "Low Shelf"},
    {2, 0, "HighShelf", "High Shelf"},
};

dsp::PeakMode peak_mode(int32_t value)
{
    if (value == kPeakModePeak) return dsp::PeakMode::Peak;
    return value == 2 ? dsp::PeakMode::RootMeanSquared : dsp::PeakMode::MeanSquared;
}

// A time input in milliseconds, never negative.
float msec_in(const void* const* inputs, int i)
{
    return dsp::max_of((float)(1000.0 * time_in(inputs, i)), 0.0f);
}

// ---- compressor --------------------------------------------------------------------
namespace compressor {

enum {
    kBypass, kAudio, kRatio, kThreshold, kAttack, kRelease, kLookahead, kKnee, kSidechain, kMode, kAnalog,
    kUpwards, kWetDry
};

constexpr OpVertex kInputs[] = {
    bool_vertex("Bypass", "When true no audio is processed, the input is copied to the output, and the envelope output is zero.", false),
    audio_vertex("Audio", "Incoming audio signal to compress."),
    float_vertex("Ratio", "Amount of gain reduction. 1 = no reduction, higher = more reduction.", 1.5f),
    float_vertex("Threshold dB", "Amplitude threshold (dB) above which gain will be reduced.", -6.0f),
    time_vertex("Attack Time", "How long it takes for audio above the threshold to reach its compressed volume level.", 0.01),
    time_vertex("Release Time", "How long it takes for audio below the threshold to return to its original volume level.", 0.1),
    time_vertex("Lookahead Time", "How much time the compressor has to lookahead and catch peaks. This delays the signal.", 0.01),
    float_vertex("Knee", "How hard or soft the gain reduction blends from no gain reduction to gain reduction. 0 dB = no blending.", 10.0f),
    audio_vertex("Sidechain", "(Optional) External audio signal to control the compressor with. If empty, uses the input audio signal."),
    enum_vertex("Envelope Mode", "The envelope-following method the compressor will use for gain detection.", kPeakModeEnum, kPeakModePeak),
    bool_vertex("Analog Mode", "Enable Analog Mode for the compressor's envelope follower.", true),
    bool_vertex("Upwards Mode", "Enable to switch from a standard downwards compresser to an upwards compressor.", false),
    float_vertex("Wet/Dry", "Ratio between the processed/wet signal and the unprocessed/dry signal. 0 is full dry, 1 is full wet, and 0.5 is 50/50.", 1.0f),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Audio", "The output audio signal."),
    audio_vertex("Gain Envelope", "The compressor's gain being applied to the signal."),
};

struct Controls {
    float ratio, threshold, attack, release, lookahead, knee;
    int32_t mode, analog, upwards;
};

Controls controls(const void* const* inputs)
{
    return {dsp::max_of(float_in(inputs, kRatio), 1.0f),
            float_in(inputs, kThreshold),
            msec_in(inputs, kAttack),
            msec_in(inputs, kRelease),
            dsp::clamp_of((float)(1000.0 * time_in(inputs, kLookahead)), 0.0f, dsp::kMaxLookaheadMsec),
            float_in(inputs, kKnee),
            int_in(inputs, kMode),
            bool_in(inputs, kAnalog) ? 1 : 0,
            bool_in(inputs, kUpwards) ? 1 : 0};
}

dsp::DynamicsMode dynamics_mode(int32_t upwards)
{
    return upwards ? dsp::DynamicsMode::UpwardsCompressor : dsp::DynamicsMode::Compressor;
}

struct State {
    struct Args {
        float sample_rate;
        int32_t block_frames;
        int32_t use_sidechain;
        Controls controls;
    };
    Args args;
    dsp::DynamicsProcessor processor;
    dsp::IntegerDelay input_delay; // delays the dry signal by the lookahead
    Rel<float> delayed;
    Controls previous;

    void build(Carver& carver)
    {
        const float sr = args.sample_rate;
        previous = args.controls;
        processor.init(carver, sr, 1);
        processor.set_ratio(previous.ratio);
        processor.set_threshold(previous.threshold);
        processor.set_attack_time(previous.attack);
        processor.set_release_time(previous.release);
        processor.set_lookahead_msec(previous.lookahead);
        processor.set_knee_bandwidth(previous.knee);
        processor.set_processing_mode(dynamics_mode(previous.upwards));
        processor.set_peak_mode(peak_mode(previous.mode));
        processor.set_analog_mode(previous.analog != 0);
        input_delay.init(carver, dsp::ceil_to_int(sr * dsp::kMaxLookaheadMsec / 1000.f) + 1,
                         (int32_t)(sr * 10.0f / 1000.0f));
        delayed = carver.take<float>((uint32_t)args.block_frames);
    }
};

State::Args make_args(const Settings& settings, const void* const* inputs, int32_t use_sidechain)
{
    return {(float)settings.sample_rate, settings.block_frames, use_sidechain, controls(inputs)};
}

State::Args create_args(const OpCreate& create)
{
    return make_args(*create.settings, create.inputs, (int32_t)((create.bound_inputs >> kSidechain) & 1));
}

uint64_t state_size(const OpCreate& create) { return build_state<State>(nullptr, create_args(create)); }

ages_result init(const OpCreate& create, const OpContext& ctx)
{
    build_state<State>(ctx.state, create_args(create));
    return AGES_OK;
}

void reset(const OpContext& ctx)
{
    const int32_t use_sidechain = state_of<State>(ctx).args.use_sidechain;
    build_state<State>(ctx.state, make_args(*ctx.settings, ctx.inputs, use_sidechain));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    zero_audio(audio_out(ctx, 1), ctx.settings->block_frames);
}

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    const float* in = audio_in(ctx.inputs, kAudio);
    float* out = audio_out(ctx, 0);
    float* envelope = audio_out(ctx, 1);
    if (bool_in(ctx.inputs, kBypass)) {
        copy_audio(in, out, frames);
        zero_audio(envelope, frames);
        return;
    }

    const Controls now = controls(ctx.inputs);
    if (s.previous.ratio != now.ratio) s.processor.set_ratio(now.ratio);
    if (s.previous.threshold != now.threshold) s.processor.set_threshold(now.threshold);
    if (!dsp::is_nearly_equal(now.attack, s.previous.attack)) s.processor.set_attack_time(now.attack);
    if (!dsp::is_nearly_equal(now.release, s.previous.release)) s.processor.set_release_time(now.release);
    if (!dsp::is_nearly_equal(now.lookahead, s.previous.lookahead)) s.processor.set_lookahead_msec(now.lookahead);
    s.input_delay.set_delay_length_samples((int32_t)(now.lookahead * (s.args.sample_rate / 1000.0f)));
    if (now.knee != s.previous.knee) s.processor.set_knee_bandwidth(now.knee);
    if (now.upwards != s.previous.upwards) s.processor.set_processing_mode(dynamics_mode(now.upwards));
    if (now.mode != s.previous.mode) s.processor.set_peak_mode(peak_mode(now.mode));
    if (now.analog != s.previous.analog) s.processor.set_analog_mode(now.analog != 0);
    s.previous = now;

    float* delayed = s.delayed.get(ctx.state);
    s.input_delay.process_audio(ctx.state, in, delayed, frames);

    s.args.use_sidechain = (int32_t)((ctx.bound_inputs >> kSidechain) & 1);
    const float* inputs[1] = {in};
    const float* keys[1] = {audio_in(ctx.inputs, kSidechain)};
    float* outputs[1] = {out};
    float* envelopes[1] = {envelope};
    s.processor.process_audio(ctx.state, inputs, frames, outputs, s.args.use_sidechain ? keys : nullptr, envelopes);

    const float mix = dsp::clamp_of(float_in(ctx.inputs, kWetDry), 0.0f, 1.0f);
    dsp::array_multiply_by_constant_in_place(out, frames, mix);
    dsp::array_multiply_add_in_place(delayed, 1.0f - mix, out, frames);
}

} // namespace compressor

// ---- limiter -----------------------------------------------------------------------
namespace limiter {

constexpr float kHardKneeDb = 0.0f;
constexpr float kSoftKneeDb = 10.0f;
constexpr float kMaxInputGainDb = 100.0f;

enum { kAudio, kInputGain, kThreshold, kRelease, kKnee };

constexpr OpVertex kInputs[] = {
    audio_vertex("Audio", "Incoming audio signal to compress."),
    float_vertex("Input Gain dB", "Gain to apply to the input before limiting, in decibels. Maximum 100 dB.", 0.0f),
    float_vertex("Threshold dB", "Amplitude threshold above which gain will be reduced.", 0.0f),
    time_vertex("Release Time", "How long it takes for audio below the threshold to return to its original volume level.", 0.1),
    enum_vertex("Knee", "Whether the limiter uses a hard or soft knee.", kKneeEnum, 0),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Audio", "The output audio signal.")};

float knee_db(int32_t knee) { return knee == 1 ? kSoftKneeDb : kHardKneeDb; }

struct State {
    struct Args {
        float sample_rate;
        float input_gain_db;
        float threshold_db;
        float release_msec;
        int32_t knee;
    };
    Args args;
    dsp::DynamicsProcessor processor;
    Args previous;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        return {(float)settings.sample_rate, dsp::min_of(float_in(inputs, kInputGain), kMaxInputGainDb),
                float_in(inputs, kThreshold), msec_in(inputs, kRelease), int_in(inputs, kKnee)};
    }

    void build(Carver& carver)
    {
        previous = args;
        processor.init(carver, args.sample_rate, 1);
        processor.set_processing_mode(dsp::DynamicsMode::Limiter);
        processor.set_input_gain(args.input_gain_db);
        processor.set_threshold(args.threshold_db);
        processor.set_attack_time(0.0f);
        processor.set_release_time(args.release_msec);
        processor.set_peak_mode(dsp::PeakMode::Peak);
        processor.set_knee_bandwidth(knee_db(args.knee));
    }
};

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const State::Args now = State::make_args(*ctx.settings, ctx.inputs);
    if (!dsp::is_nearly_equal(now.input_gain_db, s.previous.input_gain_db)) {
        s.processor.set_input_gain(now.input_gain_db);
        s.previous.input_gain_db = now.input_gain_db;
    }
    if (!dsp::is_nearly_equal(now.threshold_db, s.previous.threshold_db)) {
        s.processor.set_threshold(now.threshold_db);
        s.previous.threshold_db = now.threshold_db;
    }
    if (!dsp::is_nearly_equal(now.release_msec, s.previous.release_msec)) {
        s.processor.set_release_time(now.release_msec);
        s.previous.release_msec = now.release_msec;
    }
    if (now.knee != s.previous.knee) {
        s.processor.set_knee_bandwidth(knee_db(now.knee));
        s.previous.knee = now.knee;
    }
    s.processor.process_audio(ctx.state, audio_in(ctx.inputs, kAudio), ctx.settings->block_frames, audio_out(ctx, 0));
}

} // namespace limiter

// ---- envelope follower -------------------------------------------------------------
namespace follower {

enum { kEnable, kIn, kAttack, kRelease, kMode };
enum { kEnvelope, kAudioEnvelope };

constexpr OpVertex kInputs[] = {
    bool_vertex("Enable", "Enable the envelope follower.", true),
    audio_vertex("In", "Audio input."),
    time_vertex("Attack Time", "The attack time of the envelope follower.", 0.01),
    time_vertex("Release Time", "The release time of the envelope follower.", 0.1),
    enum_vertex("Peak Mode", "The following-method of the envelope follower.", kPeakModeEnum, kPeakModePeak),
};
constexpr OpVertex kOutputs[] = {
    vertex("Envelope", "The output envelope value of the audio signal.", AGES_AG_TYPE_FLOAT),
    audio_vertex("Audio Envelope", "The output envelope value of the audio signal (audio rate)."),
};

struct State {
    struct Args {
        float sample_rate;
        float attack_msec;
        float release_msec;
    };
    Args args;
    dsp::EnvelopeFollower follower;
    float previous_attack;
    float previous_release;
    int32_t previous_mode;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        return {(float)settings.sample_rate, msec_in(inputs, kAttack), msec_in(inputs, kRelease)};
    }

    void build(Carver&)
    {
        previous_attack = args.attack_msec;
        previous_release = args.release_msec;
        previous_mode = kPeakModePeak;
        dsp::EnvelopeFollowerParams params;
        params.sample_rate = args.sample_rate;
        params.attack_msec = args.attack_msec;
        params.release_msec = args.release_msec;
        follower.init(params);
    }
};

void silence(const OpContext& ctx)
{
    *static_cast<float*>(ctx.outputs[kEnvelope]) = 0.f;
    zero_audio(audio_out(ctx, kAudioEnvelope), ctx.settings->block_frames);
}

void reset(const OpContext& ctx)
{
    build_state<State>(ctx.state, State::make_args(*ctx.settings, ctx.inputs));
    silence(ctx);
}

void execute(const OpContext& ctx)
{
    if (!bool_in(ctx.inputs, kEnable)) {
        silence(ctx);
        return;
    }
    State& s = state_of<State>(ctx);
    const float attack = msec_in(ctx.inputs, kAttack);
    if (!dsp::is_nearly_equal(attack, s.previous_attack)) {
        s.previous_attack = attack;
        s.follower.set_attack_time(attack);
    }
    const float release = msec_in(ctx.inputs, kRelease);
    if (!dsp::is_nearly_equal(release, s.previous_release)) {
        s.previous_release = release;
        s.follower.set_release_time(release);
    }
    const int32_t mode = int_in(ctx.inputs, kMode);
    if (mode != s.previous_mode) {
        s.previous_mode = mode;
        s.follower.set_mode(peak_mode(mode));
    }
    s.follower.process_audio(audio_in(ctx.inputs, kIn), ctx.settings->block_frames, audio_out(ctx, kAudioEnvelope));
    *static_cast<float*>(ctx.outputs[kEnvelope]) = s.follower.envelope[0];
}

} // namespace follower

// ---- dynamic filter ----------------------------------------------------------------
namespace dynamic {

enum {
    kAudio, kSidechain, kType, kFrequency, kQ, kThreshold, kRatio, kKnee, kRange, kGain, kAttack, kRelease, kMode,
    kAnalog
};

constexpr OpVertex kInputs[] = {
    audio_vertex("Audio", "Incoming audio signal."),
    audio_vertex("Sidechain", "(Optional) External audio signal to control the filter with. If empty, uses the input audio signal."),
    enum_vertex("FilterType", "Filter shape to use.", kDynamicTypeEnum, 0),
    float_vertex("Frequency", "The center frequency of the filter.", 1000.0f),
    float_vertex("Q", "Filter Q, or resonance, controls the steepness of the filter.", 1.0f),
    float_vertex("Threshold dB", "Amplitude threshold (dB) above which gain will be reduced.", -12.0f),
    float_vertex("Ratio", "Amount of gain reduction. 1 = no reduction, higher = more reduction.", 4.0f),
    float_vertex("Knee", "How hard or soft the gain reduction blends from no gain reduction to gain reduction. 0 dB, no blending.", 12.0f),
    float_vertex("Range", "The maximum gain reduction (dB) allowed. Negative values apply compression, positive values flip it into an expander.", -60.0f),
    OpVertex{"Gain", "Gain (dB)", "Amount of make-up gain to apply", AGES_AG_TYPE_FLOAT, 0, 0, 0, float_bits(0.f)},
    time_vertex("AttackTime", "How long it takes for audio above the threshold to reach its compressed volume level.", 0.01),
    time_vertex("ReleaseTime", "How long it takes for audio below the threshold to return to its original volume level.", 0.1),
    enum_vertex("EnvelopeMode", "The envelope-following method the compressor will use for gain detection.", kPeakModeEnum, kPeakModeMeanSquared),
    bool_vertex("AnalogMode", "Enable Analog Mode for the compressor's envelope follower.", true),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Audio", "The output audio signal.")};

struct State {
    struct Args {
        float sample_rate;
        int32_t use_sidechain;
    };
    Args args;
    dsp::DynamicStateVariableFilter filter;

    void build(Carver&) { filter.init(args.sample_rate, 1); }

    void update(const void* const* inputs)
    {
        filter.set_frequency(float_in(inputs, kFrequency));
        filter.set_q(float_in(inputs, kQ));
        filter.set_dynamic_range(float_in(inputs, kRange));
        filter.set_ratio(float_in(inputs, kRatio));
        filter.set_threshold(float_in(inputs, kThreshold));
        filter.set_attack_time((float)(1000.0 * time_in(inputs, kAttack)));
        filter.set_release_time((float)(1000.0 * time_in(inputs, kRelease)));
        filter.set_knee(float_in(inputs, kKnee));
        filter.set_gain(float_in(inputs, kGain));
        filter.set_analog(bool_in(inputs, kAnalog));
        const int32_t type = int_in(inputs, kType);
        filter.set_filter_type(type == 1 || type == 2 ? (dsp::DynamicFilterType)type : dsp::DynamicFilterType::Bell);
        filter.set_env_mode(peak_mode(int_in(inputs, kMode)));
    }
};

State::Args create_args(const OpCreate& create)
{
    return {(float)create.settings->sample_rate, (int32_t)((create.bound_inputs >> kSidechain) & 1)};
}

uint64_t state_size(const OpCreate& create) { return build_state<State>(nullptr, create_args(create)); }

ages_result init(const OpCreate& create, const OpContext& ctx)
{
    build_state<State>(ctx.state, create_args(create));
    state_of<State>(ctx).update(create.inputs);
    return AGES_OK;
}

void reset(const OpContext& ctx)
{
    const State::Args args = state_of<State>(ctx).args;
    build_state<State>(ctx.state, args);
    state_of<State>(ctx).update(ctx.inputs);
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    s.args.use_sidechain = (int32_t)((ctx.bound_inputs >> kSidechain) & 1);
    s.update(ctx.inputs);
    s.filter.process_audio(audio_in(ctx.inputs, kAudio), audio_out(ctx, 0),
                           s.args.use_sidechain ? audio_in(ctx.inputs, kSidechain) : nullptr,
                           ctx.settings->block_frames);
}

} // namespace dynamic

} // namespace

const EnumDesc g_enum_envelope_peak_mode = {kPeakModeEnum, kPeakModes, count_of(kPeakModes), 0};
const EnumDesc g_enum_limiter_knee_mode = {kKneeEnum, kKnees, count_of(kKnees), 0};
const EnumDesc g_enum_dynamic_filter_type = {kDynamicTypeEnum, kDynamicTypes, count_of(kDynamicTypes), 0};

const OpDesc g_op_compressor = {
    "ages.dynamics.compressor", "ages.dynamics.compressor", "", "Compressor", "Dynamics",
    "Lowers the dynamic range of a signal.",
    1, 0, 1, 16,
    compressor::kInputs, count_of(compressor::kInputs), count_of(compressor::kOutputs), compressor::kOutputs,
    compressor::state_size, compressor::init, compressor::execute, compressor::reset, nullptr, nullptr,
};

const OpDesc g_op_limiter = {
    "ages.dynamics.limiter", "ages.dynamics.limiter", "", "Limiter", "Dynamics",
    "Prevents a signal from going above a given threshold.",
    1, 0, 1, 16,
    limiter::kInputs, count_of(limiter::kInputs), count_of(limiter::kOutputs), limiter::kOutputs,
    op_state_size<limiter::State, limiter::State::make_args>, op_init<limiter::State, limiter::State::make_args>,
    limiter::execute, op_reset<limiter::State, limiter::State::make_args, 1>, nullptr, nullptr,
};

const OpDesc g_op_envelope_follower = {
    "ages.analysis.envelope_follower", "ages.analysis.envelope_follower", "", "Envelope Follower", "Envelopes",
    "Outputs an envelope from an input audio signal.",
    1, 0, 1, 16,
    follower::kInputs, count_of(follower::kInputs), count_of(follower::kOutputs), follower::kOutputs,
    op_state_size<follower::State, follower::State::make_args>,
    op_init<follower::State, follower::State::make_args>, follower::execute, follower::reset, nullptr, nullptr,
};

const OpDesc g_op_filter_dynamic = {
    "ages.filter.dynamic", "ages.filter.dynamic", "", "Dynamic Filter", "Filters",
    "Filters a band of audio based on the strength of the input signal.",
    1, 0, 1, 16,
    dynamic::kInputs, count_of(dynamic::kInputs), count_of(dynamic::kOutputs), dynamic::kOutputs,
    dynamic::state_size, dynamic::init, dynamic::execute, dynamic::reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
