// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundStereoDelayNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundDopplerPitchShiftNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The stereo delay and doppler pitch shift operators as op functions over a
//    POD state; reset rebuilds the state.
//  - A NaN Max Delay Time means the default.
#include "epic/dsp/delay.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/tap_delay_pitch_shifter.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

// ---- stereo delay ------------------------------------------------------------------
namespace stereo {

constexpr float kMinDelaySeconds = 0.001f;
constexpr float kMaxDelaySeconds = 1000.f;
constexpr float kDefaultMaxDelaySeconds = 2.5f;

enum Mode { kNormal, kCross, kPingPong };
enum { kInLeft, kInRight, kMode, kDelayTime, kRatio, kDry, kWet, kFeedback, kMaxDelayTime, kReset };

constexpr char kModeEnum[] = "ages.enum.stereo_delay_mode";
constexpr EnumEntryDesc kModes[] = {
    {kNormal, 0, "Normal", "Normal"},
    {kCross, 0, "Cross", "Cross"},
    {kPingPong, 0, "PingPong", "Ping Pong"},
};

constexpr OpVertex kInputs[] = {
    audio_vertex("In Left", "Left channel audio input."),
    audio_vertex("In Right", "Right channel audio input."),
    enum_vertex("Delay Mode", "Delay mode.", kModeEnum, kPingPong),
    time_vertex("Delay Time", "The amount of time to delay the audio.", 1.0),
    float_vertex("Delay Ratio", "Delay spread for left and right channels. Allows left and right channels to have differential delay amounts. Useful for stereo channel decorrelation", 0.1f),
    float_vertex("Dry Level", "The dry level of the delay.", 0.0f),
    float_vertex("Wet Level", "The wet level of the delay.", 1.0f),
    float_vertex("Feedback", "Feedback amount.", 0.0f),
    time_vertex("Max Delay Time", "The maximum amount of time to delay the audio.", 2.5,
                AGES_AG_VERTEX_CONSTRUCTOR | AGES_AG_VERTEX_ADVANCED),
    trigger_vertex("Reset", "Resets the delay buffer."),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Out Left", "Left channel audio output."),
    audio_vertex("Out Right", "Right channel audio output."),
};

float delay_msec(const void* const* inputs, float max_seconds)
{
    return 1000.0f * dsp::clamp_of((float)time_in(inputs, kDelayTime), 0.0f, max_seconds);
}
float delay_ratio(const void* const* inputs) { return dsp::clamp_of(float_in(inputs, kRatio), -1.0f, 1.0f); }

struct State {
    struct Args {
        float sample_rate;
        float max_delay_seconds;
        float delay_msec;
        float ratio;
    };
    Args args;
    dsp::Delay left;
    dsp::Delay right;
    float previous_delay_msec;
    float previous_ratio;

    void build(Carver& carver)
    {
        previous_delay_msec = args.delay_msec;
        previous_ratio = args.ratio;
        left.init(carver, args.sample_rate, args.max_delay_seconds);
        right.init(carver, args.sample_rate, args.max_delay_seconds);
        left.set_delay_msec(previous_delay_msec * (1.0f + previous_ratio));
        right.set_delay_msec(previous_delay_msec * (1.0f - previous_ratio));
    }
};

State::Args make_args(const Settings& settings, const void* const* inputs, float max_seconds)
{
    return {(float)settings.sample_rate, max_seconds, delay_msec(inputs, max_seconds), delay_ratio(inputs)};
}

State::Args create_args(const OpCreate& create)
{
    float seconds = (float)time_in(create.inputs, kMaxDelayTime);
    if (dsp::is_nan(seconds)) seconds = kDefaultMaxDelaySeconds;
    return make_args(*create.settings, create.inputs, dsp::clamp_of(seconds, kMinDelaySeconds, kMaxDelaySeconds));
}

uint64_t state_size(const OpCreate& create) { return build_state<State>(nullptr, create_args(create)); }

ages_result init(const OpCreate& create, const OpContext& ctx)
{
    build_state<State>(ctx.state, create_args(create));
    return AGES_OK;
}

void reset(const OpContext& ctx)
{
    const float max_seconds = state_of<State>(ctx).args.max_delay_seconds;
    build_state<State>(ctx.state, make_args(*ctx.settings, ctx.inputs, max_seconds));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    zero_audio(audio_out(ctx, 1), ctx.settings->block_frames);
}

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    void* base = ctx.state;
    const auto restart = [&](int32_t, int32_t) {
        s.left.reset(base);
        s.right.reset(base);
    };
    trigger_in(ctx.inputs, kReset).execute_block([](int32_t, int32_t) {}, restart);

    const float msec = delay_msec(ctx.inputs, s.args.max_delay_seconds);
    const float ratio = delay_ratio(ctx.inputs);
    if (!dsp::is_nearly_equal(s.previous_delay_msec, msec) || !dsp::is_nearly_equal(s.previous_ratio, ratio)) {
        s.previous_delay_msec = msec;
        s.previous_ratio = ratio;
        s.left.set_eased_delay_msec(msec * (1.0f + ratio));
        s.right.set_eased_delay_msec(msec * (1.0f - ratio));
    }

    const float* in_left = audio_in(ctx.inputs, kInLeft);
    const float* in_right = audio_in(ctx.inputs, kInRight);
    float* out_left = audio_out(ctx, 0);
    float* out_right = audio_out(ctx, 1);
    const int32_t frames = ctx.settings->block_frames;
    const float feedback = dsp::clamp_of(float_in(ctx.inputs, kFeedback), 0.0f, 1.0f - dsp::kSmallNumber);
    const float dry = dsp::clamp_of(float_in(ctx.inputs, kDry), 0.0f, 1.0f);
    const float wet = dsp::clamp_of(float_in(ctx.inputs, kWet), 0.0f, 1.0f);
    int32_t mode = int_in(ctx.inputs, kMode);
    if (mode < kNormal || mode > kPingPong) mode = kNormal;

    // The cross and ping-pong modes feed each line from the other input.
    const bool crossed = mode != kNormal;
    const bool swap_feedback = mode == kPingPong;
    const bool has_feedback = !dsp::is_nearly_zero(feedback);
    for (int32_t i = 0; i < frames; ++i) {
        const float dry_left = in_left[i];
        const float dry_right = in_right[i];
        float to_left = crossed ? dry_right : dry_left;
        float to_right = crossed ? dry_left : dry_right;
        // Both lines are read before either is written. In the ping-pong mode
        // each line is fed back from the other.
        if (has_feedback) {
            const float from_left = s.left.read(base);
            const float from_right = s.right.read(base);
            to_left += feedback * (swap_feedback ? from_right : from_left);
            to_right += feedback * (swap_feedback ? from_left : from_right);
        }
        out_left[i] = wet * s.left.process_audio_sample(base, to_left) + dry * dry_left;
        out_right[i] = wet * s.right.process_audio_sample(base, to_right) + dry * dry_right;
    }
}

} // namespace stereo

// ---- doppler pitch shift -----------------------------------------------------------
namespace pitch {

enum { kIn, kShift, kLength };

constexpr OpVertex kInputs[] = {
    audio_vertex("In", "Input audio buffer."),
    float_vertex("Pitch Shift", "The amount to pitch shift the audio signal, in semitones.", 0.0f),
    float_vertex("Delay Length", "The delay length of the internal delay buffer in milliseconds (10 ms to 100 ms). Changing this can reduce artifacts in certain pitch shift regions.", 30.0f),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out", "Output audio buffer.")};

struct State {
    struct Args {
        float sample_rate;
        float shift;
        float length;
    };
    Args args;
    dsp::Delay delay;
    dsp::TapDelayPitchShifter shifter;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        return {(float)settings.sample_rate, float_in(inputs, kShift), float_in(inputs, kLength)};
    }

    void build(Carver& carver)
    {
        delay.init(carver, args.sample_rate, 0.001f * dsp::TapDelayPitchShifter::kMaxDelayLength);
        shifter.init(args.sample_rate, args.shift, args.length);
    }
};

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    s.shifter.set_delay_length(float_in(ctx.inputs, kLength));
    s.shifter.set_pitch_shift(float_in(ctx.inputs, kShift));
    s.shifter.process_audio(s.delay, ctx.state, audio_in(ctx.inputs, kIn), ctx.settings->block_frames,
                            audio_out(ctx, 0));
}

} // namespace pitch

} // namespace

const EnumDesc g_enum_stereo_delay_mode = {stereo::kModeEnum, stereo::kModes, count_of(stereo::kModes), 0};

const OpDesc g_op_delay_stereo = {
    "ages.delay.stereo", "ages.delay.stereo", "", "Stereo Delay", "Delays",
    "Delays a stereo audio buffer by the specified amount.",
    1, 0, 1, 16,
    stereo::kInputs, count_of(stereo::kInputs), count_of(stereo::kOutputs), stereo::kOutputs,
    stereo::state_size, stereo::init, stereo::execute, stereo::reset, nullptr, nullptr,
};

const OpDesc g_op_delay_pitch_shift = {
    "ages.delay.pitch_shift", "ages.delay.pitch_shift", "", "Delay Pitch Shift", "Delays",
    "Pitch shifts the audio buffer using a delay-based doppler-shift method.",
    1, 0, 1, 16,
    pitch::kInputs, count_of(pitch::kInputs), count_of(pitch::kOutputs), pitch::kOutputs,
    op_state_size<pitch::State, pitch::State::make_args>, op_init<pitch::State, pitch::State::make_args>,
    pitch::execute, op_reset<pitch::State, pitch::State::make_args, 1>, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
