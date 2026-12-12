// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundDelayNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - TDelayNodeOperator as op functions over a POD state; the delay time type
//    (time or audio) is a template parameter giving two ops.
//  - The delay buffer is carved for Max Delay Time at init (a NaN there means the
//    default); vertex data in constant tables; names are ours.
//  - Reset rebuilds the state exactly as construction does.
#include "epic/dsp/delay.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr float kMinMaxDelaySeconds = 0.001f;
constexpr float kMaxMaxDelaySeconds = 1000.f;
constexpr double kDefaultMaxDelaySeconds = 5.0;

enum { kIn, kDelayTime, kDry, kWet, kFeedback, kMaxDelayTime, kReset };

constexpr OpVertex kIn0 = audio_vertex("In", "Audio input.");
constexpr OpVertex kDry0 = float_vertex("Dry Level", "The dry level of the delay.", 0.0f);
constexpr OpVertex kWet0 = float_vertex("Wet Level", "The wet level of the delay.", 1.0f);
constexpr OpVertex kFeedback0 = float_vertex("Feedback", "Feedback amount.", 0.0f);
constexpr OpVertex kMax0 = time_vertex("Max Delay Time", "The maximum amount of time to delay the audio.",
                                       kDefaultMaxDelaySeconds,
                                       AGES_AG_VERTEX_CONSTRUCTOR | AGES_AG_VERTEX_ADVANCED);
constexpr OpVertex kReset0 = trigger_vertex("Reset", "Resets the delay buffer.");

constexpr OpVertex kTimeInputs[] = {
    kIn0, time_vertex("Delay Time", "The amount of time to delay the audio.", 1.0),
    kDry0, kWet0, kFeedback0, kMax0, kReset0,
};
constexpr OpVertex kAudioTimeInputs[] = {
    kIn0, audio_vertex("Delay Time", "The amount of time to delay the audio."),
    kDry0, kWet0, kFeedback0, kMax0, kReset0,
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out", "Audio output.")};

struct DelayState {
    struct Args {
        float sample_rate;
        float max_delay_seconds;
    };
    Args args;
    dsp::Delay delay;
    float previous_delay_msec;
    float feedback_sample;

    void build(Carver& carver)
    {
        feedback_sample = 0.f;
        previous_delay_msec = -1.0f;
        delay.init(carver, args.sample_rate, args.max_delay_seconds);
    }

    float clamped_delay_msec(float seconds) const
    {
        return 1000.0f * dsp::clamp_of(seconds, 0.0f, args.max_delay_seconds);
    }
};

DelayState::Args delay_args(const Settings& settings, const void* const* inputs)
{
    float seconds = (float)time_in(inputs, kMaxDelayTime);
    if (dsp::is_nan(seconds)) seconds = (float)kDefaultMaxDelaySeconds;
    return {(float)settings.sample_rate, dsp::clamp_of(seconds, kMinMaxDelaySeconds, kMaxMaxDelaySeconds)};
}

uint64_t delay_state_size(const OpCreate& create)
{
    return build_state<DelayState>(nullptr, delay_args(*create.settings, create.inputs));
}

ages_result delay_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<DelayState>(ctx.state, delay_args(*create.settings, create.inputs));
    return AGES_OK;
}

void delay_reset(const OpContext& ctx)
{
    // Max Delay Time is a constructor value: keep the one the state was built with.
    const DelayState::Args args = state_of<DelayState>(ctx).args;
    build_state<DelayState>(ctx.state, args);
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

// DelayTime is a time slot, or an audio block of seconds.
template <bool kAudioTime>
float delay_seconds(const OpContext& ctx, int32_t frame)
{
    if constexpr (kAudioTime) return audio_in(ctx.inputs, kDelayTime)[frame];
    else return (float)time_in(ctx.inputs, kDelayTime);
}

template <bool kAudioTime>
void delay_execute_frames(const OpContext& ctx, DelayState& s, int32_t start, int32_t end)
{
    const float* in = audio_in(ctx.inputs, kIn);
    float* out = audio_out(ctx, 0);
    const float feedback = dsp::clamp_of(float_in(ctx.inputs, kFeedback), 0.0f, 1.0f - dsp::kSmallNumber);
    const float dry = dsp::clamp_of(float_in(ctx.inputs, kDry), 0.0f, 1.0f);
    const float wet = dsp::clamp_of(float_in(ctx.inputs, kWet), 0.0f, 1.0f);
    const bool has_feedback = !dsp::is_nearly_zero(feedback);
    void* base = ctx.state;

    if constexpr (!kAudioTime) {
        const float delay_msec = s.clamped_delay_msec(delay_seconds<kAudioTime>(ctx, 0));
        if (!dsp::is_nearly_equal(s.previous_delay_msec, delay_msec)) {
            s.previous_delay_msec = delay_msec;
            s.delay.set_eased_delay_msec(s.previous_delay_msec);
        }
    }
    if (!has_feedback) s.feedback_sample = 0.0f;

    for (int32_t i = start; i < end; ++i) {
        if constexpr (kAudioTime) s.delay.set_delay_msec(s.clamped_delay_msec(delay_seconds<kAudioTime>(ctx, i)));
        const float x = in[i];
        if (has_feedback) {
            out[i] = wet * s.delay.process_audio_sample(base, x + s.feedback_sample * feedback) + dry * x;
            s.feedback_sample = out[i];
        } else {
            out[i] = wet * s.delay.process_audio_sample(base, x) + dry * x;
        }
    }
}

template <bool kAudioTime>
void delay_execute(const OpContext& ctx)
{
    DelayState& s = state_of<DelayState>(ctx);
    if (s.previous_delay_msec < 0.0f) {
        s.previous_delay_msec = s.clamped_delay_msec(delay_seconds<kAudioTime>(ctx, 0));
        s.delay.set_delay_msec(s.previous_delay_msec);
    }
    trigger_in(ctx.inputs, kReset).execute_block(
        [&](int32_t start, int32_t end) { delay_execute_frames<kAudioTime>(ctx, s, start, end); },
        [&](int32_t start, int32_t end) {
            s.feedback_sample = 0.f;
            s.delay.reset_with_fade(ctx.state);
            delay_execute_frames<kAudioTime>(ctx, s, start, end);
        });
}

constexpr const char* kDescription = "Delays an audio buffer by the specified amount.";

} // namespace

const OpDesc g_op_delay = {
    "ages.delay.delay", "ages.delay.delay", "", "Delay (Time)", "Delays", kDescription,
    1, 0, 1, 16,
    kTimeInputs, count_of(kTimeInputs), count_of(kOutputs), kOutputs,
    delay_state_size, delay_init, delay_execute<false>, delay_reset, nullptr, nullptr,
};

const OpDesc g_op_delay_audio_time = {
    "ages.delay.delay.audio_time", "ages.delay.delay", "audio_time", "Delay (Audio)", "Delays", kDescription,
    1, 0, 1, 16,
    kAudioTimeInputs, count_of(kAudioTimeInputs), count_of(kOutputs), kOutputs,
    delay_state_size, delay_init, delay_execute<true>, delay_reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
