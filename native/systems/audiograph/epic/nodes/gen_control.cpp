// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundCrossfadeNode.cpp,
//           MetasoundSwitchAndRampNode.cpp, MetasoundInterpToNode.cpp, MetasoundSampleAndHoldNode.cpp,
//           MetasoundValueNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Public/MetasoundValueNode.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become op functions over POD state.
//  - Resetting a Crossfade also clears its previous gains, so it ramps in as a
//    new one does.
//  - Interp To uses the track B port of the volume fader.
//  - Names are ours.
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/volume_fader.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

constexpr auto ignore = [](int32_t, int32_t) {};

// ---- crossfade --------------------------------------------------------------------------------
// Inputs Crossfade Value, In 0..N-1.
template <int N>
struct CrossfadeState {
    float previous_value;
    float alpha;
    int32_t index_a;
    int32_t index_b;
    float previous_gains[N];
};

template <int N>
uint64_t crossfade_state_size(const OpCreate&) { return sizeof(CrossfadeState<N>); }

template <int N>
void crossfade_select(const OpContext& ctx)
{
    CrossfadeState<N>& s = state_of<CrossfadeState<N>>(ctx);
    const float value = dsp::clamp_of(float_in(ctx.inputs, 0), 0.0f, (float)(N - 1));
    if (!dsp::is_nearly_equal(value, s.previous_value)) {
        s.previous_value = value;
        s.index_a = dsp::clamp_of(truncate_int32(__builtin_floorf(value)), 0, N - 1);
        s.index_b = s.index_a + 1 < N - 1 ? s.index_a + 1 : N - 1;
        s.alpha = value - (float)s.index_a;
    }
}
template <int N>
void crossfade_float(const OpContext& ctx)
{
    crossfade_select<N>(ctx);
    const CrossfadeState<N>& s = state_of<CrossfadeState<N>>(ctx);
    float_out(ctx, 0) =
        dsp::lerp(float_in(ctx.inputs, 1 + s.index_a), float_in(ctx.inputs, 1 + s.index_b), s.alpha);
}
template <int N>
void crossfade_audio(const OpContext& ctx)
{
    crossfade_select<N>(ctx);
    CrossfadeState<N>& s = state_of<CrossfadeState<N>>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    float* out = audio_out(ctx, 0);
    zero_audio(out, frames);
    for (int i = 0; i < N; ++i) {
        const float gain = i == s.index_a ? 1.0f - s.alpha : (i == s.index_b ? s.alpha : 0.0f);
        if (gain != 0.0f || s.previous_gains[i] != 0.0f)
            dsp::array_mix_in(audio_in(ctx.inputs, 1 + i), out, frames, s.previous_gains[i], gain);
        s.previous_gains[i] = gain;
    }
}
template <int N>
void crossfade_clear(CrossfadeState<N>& s)
{
    s.previous_value = -1.0f;
    s.alpha = 0.0f;
    s.index_a = 0;
    s.index_b = 0;
    for (float& gain : s.previous_gains) gain = 0.0f;
}
template <int N, void (*kRun)(const OpContext&)>
ages_result crossfade_init(const OpCreate&, const OpContext& ctx)
{
    crossfade_clear(state_of<CrossfadeState<N>>(ctx));
    kRun(ctx);
    return AGES_OK;
}
template <int N, void (*kRun)(const OpContext&)>
void crossfade_reset(const OpContext& ctx)
{
    crossfade_clear(state_of<CrossfadeState<N>>(ctx));
    kRun(ctx);
}

// ---- switch and ramp --------------------------------------------------------------------------
enum { kSwitchTrigger, kSwitchAudio, kSmoothTime };

struct SwitchState {
    float most_recent;
    float discontinuity;
    int32_t ramp_samples;
    int32_t ramp_index;
};
uint64_t switch_state_size(const OpCreate&) { return sizeof(SwitchState); }
ages_result switch_init(const OpCreate&, const OpContext& ctx)
{
    state_of<SwitchState>(ctx) = {0.0f, 0.0f, 0, 0};
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    return AGES_OK;
}
void switch_reset(const OpContext& ctx)
{
    state_of<SwitchState>(ctx) = {0.0f, 0.0f, 0, 0};
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}
void switch_execute(const OpContext& ctx)
{
    SwitchState& s = state_of<SwitchState>(ctx);
    const float* in = audio_in(ctx.inputs, kSwitchAudio);
    float* out = audio_out(ctx, 0);
    const auto run = [&](int32_t start, int32_t end) {
        if (end <= start) return;
        int32_t i = start;
        for (; i < end && s.ramp_index < s.ramp_samples; ++i, ++s.ramp_index) {
            const float fraction = (float)s.ramp_index / (float)s.ramp_samples;
            out[i] = in[i] + (1.0f - fraction) * s.discontinuity;
        }
        for (; i < end; ++i) out[i] = in[i];
        s.most_recent = out[end - 1];
    };
    trigger_in(ctx.inputs, kSwitchTrigger).execute_block(run, [&](int32_t start, int32_t end) {
        if (end <= start) return;
        s.discontinuity = s.most_recent - in[start];
        const float samples = (float)ctx.settings->sample_rate * (float)time_in(ctx.inputs, kSmoothTime);
        const int32_t count = truncate_int32(samples);
        s.ramp_samples = count > 1 ? count : 1;
        s.ramp_index = 0;
        run(start, end);
    });
}

// ---- interp to ----------------------------------------------------------------------------------
enum { kInterpTime, kTarget };

struct InterpState {
    dsp::VolumeFader fader;
    float previous_target;
};
uint64_t interp_state_size(const OpCreate&) { return sizeof(InterpState); }
void interp_reset(const OpContext& ctx)
{
    InterpState& s = state_of<InterpState>(ctx);
    const float target = float_in(ctx.inputs, kTarget);
    s.fader.init();
    s.fader.set_volume(target);
    s.previous_target = target;
    float_out(ctx, 0) = target;
}
ages_result interp_init(const OpCreate&, const OpContext& ctx)
{
    interp_reset(ctx);
    return AGES_OK;
}
void interp_execute(const OpContext& ctx)
{
    InterpState& s = state_of<InterpState>(ctx);
    const float target = float_in(ctx.inputs, kTarget);
    if (!dsp::is_nearly_equal(s.previous_target, target)) {
        s.previous_target = target;
        s.fader.start_fade(target, (float)time_in(ctx.inputs, kInterpTime), dsp::FaderCurve::Linear);
    }
    if (s.fader.is_fading()) s.fader.update(1.0f / ctx.settings->block_rate);
    float_out(ctx, 0) = s.fader.get_volume();
}

// ---- sample and hold -----------------------------------------------------------------------------
struct HoldState {
    float value;
};
uint64_t hold_state_size(const OpCreate&) { return sizeof(HoldState); }
void hold_fill(const OpContext& ctx, float value, int32_t start, int32_t end)
{
    float* out = audio_out(ctx, 1);
    for (int32_t i = start; i < end; ++i) out[i] = value;
}
void hold_reset(const OpContext& ctx)
{
    HoldState& s = state_of<HoldState>(ctx);
    s.value = audio_in(ctx.inputs, 1)[0];
    clear_trigger(trigger_out(ctx, 0));
    hold_fill(ctx, s.value, 0, ctx.settings->block_frames);
}
ages_result hold_init(const OpCreate&, const OpContext& ctx)
{
    HoldState& s = state_of<HoldState>(ctx);
    s.value = audio_in(ctx.inputs, 1)[0];
    hold_fill(ctx, s.value, 0, ctx.settings->block_frames);
    return AGES_OK;
}
void hold_execute(const OpContext& ctx)
{
    HoldState& s = state_of<HoldState>(ctx);
    // On Sample And Hold is the input trigger itself (5.9 binds it).
    trigger_out(ctx, 0) = trigger_in(ctx.inputs, 0);
    trigger_in(ctx.inputs, 0).execute_block(
        [&](int32_t start, int32_t end) { hold_fill(ctx, s.value, start, end); },
        [&](int32_t start, int32_t end) {
            if (start < ctx.settings->block_frames) s.value = audio_in(ctx.inputs, 1)[start];
            hold_fill(ctx, s.value, start, end);
        });
}

// ---- value ---------------------------------------------------------------------------------------
enum { kSet, kValueReset, kInitValue, kTargetValue };
enum { kOnSet, kOnReset, kValueOut };

template <typename T> const T& value_in(const void* const* inputs, int i) { return *static_cast<const T*>(inputs[i]); }
template <typename T> T& value_out(const OpContext& ctx) { return *static_cast<T*>(ctx.outputs[kValueOut]); }

template <typename T>
ages_result value_init(const OpCreate&, const OpContext& ctx)
{
    value_out<T>(ctx) = value_in<T>(ctx.inputs, kInitValue);
    return AGES_OK;
}
template <typename T>
void value_reset(const OpContext& ctx)
{
    clear_trigger(trigger_out(ctx, kOnSet));
    clear_trigger(trigger_out(ctx, kOnReset));
    value_out<T>(ctx) = value_in<T>(ctx.inputs, kInitValue);
}
template <typename T>
void value_execute(const OpContext& ctx)
{
    Trigger& on_set = trigger_out(ctx, kOnSet);
    Trigger& on_reset = trigger_out(ctx, kOnReset);
    on_reset.advance_block();
    on_set.advance_block();
    // Set wins over Reset in the same block, whatever their frames.
    if (trigger_in(ctx.inputs, kValueReset).num_triggered_in_block())
        value_out<T>(ctx) = value_in<T>(ctx.inputs, kInitValue);
    if (trigger_in(ctx.inputs, kSet).num_triggered_in_block())
        value_out<T>(ctx) = value_in<T>(ctx.inputs, kTargetValue);
    trigger_in(ctx.inputs, kValueReset).execute_block(ignore, [&](int32_t start, int32_t) {
        on_reset.trigger_frame(start);
    });
    trigger_in(ctx.inputs, kSet).execute_block(ignore, [&](int32_t start, int32_t) { on_set.trigger_frame(start); });
}

// ---- vertex data ----------------------------------------------------------------------------------
constexpr OpVertex kCrossfadeValue = float_vertex(
    "Crossfade Value",
    "Crossfade value to crossfade across inputs. Output will be the float value between adjacent whole number "
    "values.",
    0.0f);

#define AGES_FADE_FLOAT(i) float_vertex("In " #i, "Cross fade " #i " input.", 0.0f)
#define AGES_FADE_AUDIO(i) audio_vertex("In " #i, "Cross fade " #i " input.")
#define AGES_FADE_TABLE(NAME, MAKE)                                                                       \
    constexpr OpVertex NAME[9] = {kCrossfadeValue, MAKE(0), MAKE(1), MAKE(2), MAKE(3),                    \
                                  MAKE(4),         MAKE(5), MAKE(6), MAKE(7)}
AGES_FADE_TABLE(kFadeFloatInputs, AGES_FADE_FLOAT);
AGES_FADE_TABLE(kFadeAudioInputs, AGES_FADE_AUDIO);
constexpr OpVertex kFadeFloatOutputs[] = {vertex("Out", "Output value.", AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kFadeAudioOutputs[] = {vertex("Out", "Output value.", AGES_AG_TYPE_AUDIO)};

constexpr OpVertex kSwitchInputs[] = {
    trigger_vertex("Trigger", "Trigger at the moment of the discontinuity that should be smoothed."),
    audio_vertex("In Audio", "The audio input."),
    time_vertex("Smooth Time", "The amount of time to smooth the discontinuity over.", 0.01f),
};
constexpr OpVertex kSwitchOutputs[] = {
    vertex("Out Audio", "Output audio with the discontinuity smoothed.", AGES_AG_TYPE_AUDIO)};

constexpr OpVertex kInterpInputs[] = {
    time_vertex("Interp Time", "The time to interpolate from the current value to the target value.", 0.1f),
    float_vertex("Target", "Target value.", 1.0f),
};
constexpr OpVertex kInterpOutputs[] = {vertex("Value", "The current value.", AGES_AG_TYPE_FLOAT)};

constexpr OpVertex kHoldInputs[] = {
    trigger_vertex("Sample And Hold", "Trigger to sample and hold the input audio."),
    audio_vertex("In", "The audio input to sample."),
};
constexpr OpVertex kHoldOutputs[] = {
    trigger_vertex("On Sample And Hold", "Triggers when the input sample and hold is triggered."),
    vertex("Out", "Sampled output value.", AGES_AG_TYPE_AUDIO),
};

constexpr const char* kInitText = "Value to initialize the output value to.";
constexpr const char* kTargetText = "Value to immediately set the output to when triggered.";
constexpr OpVertex kSetTriggerIn = trigger_vertex("Set", "Trigger to write the set value to the output.");
constexpr OpVertex kResetTriggerIn = trigger_vertex("Reset", "Trigger to reset the value to the initial value.");
constexpr OpVertex kValueFloatIn[] = {kSetTriggerIn, kResetTriggerIn, float_vertex("Init Value", kInitText, 0.0f),
                                      float_vertex("Target Value", kTargetText, 0.0f)};
constexpr OpVertex kValueIntIn[] = {kSetTriggerIn, kResetTriggerIn, int_vertex("Init Value", kInitText, 0),
                                    int_vertex("Target Value", kTargetText, 0)};
constexpr OpVertex kValueBoolIn[] = {kSetTriggerIn, kResetTriggerIn, bool_vertex("Init Value", kInitText, false),
                                     bool_vertex("Target Value", kTargetText, false)};
constexpr OpVertex kValueStringIn[] = {kSetTriggerIn, kResetTriggerIn,
                                       vertex("Init Value", kInitText, AGES_AG_TYPE_STRING),
                                       vertex("Target Value", kTargetText, AGES_AG_TYPE_STRING)};
constexpr OpVertex kOnSetOut = trigger_vertex("On Set", "Triggered when the set input is triggered.");
constexpr OpVertex kOnResetOut = trigger_vertex("On Reset", "Triggered when the reset input is triggered.");
constexpr const char* kOutputText = "The current output value.";
constexpr OpVertex kValueFloatOut[] = {kOnSetOut, kOnResetOut,
                                       vertex("Output Value", kOutputText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kValueIntOut[] = {kOnSetOut, kOnResetOut,
                                     vertex("Output Value", kOutputText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kValueBoolOut[] = {kOnSetOut, kOnResetOut,
                                      vertex("Output Value", kOutputText, AGES_AG_TYPE_BOOL)};
constexpr OpVertex kValueStringOut[] = {kOnSetOut, kOnResetOut,
                                        vertex("Output Value", kOutputText, AGES_AG_TYPE_STRING)};

#define AGES_CROSSFADE(type, label, inputs, outputs, run, n)                                                \
    {"ages.mix.crossfade." type "." #n, "ages.mix.crossfade", type "." #n,                                  \
     "Crossfade (" label ", " #n ")", "Mix", "Crossfades inputs to outputs.", 1, 0, 1, 16, inputs, n + 1,   \
     1, outputs, crossfade_state_size<n>, crossfade_init<n, run<n>>, run<n>, crossfade_reset<n, run<n>>,    \
     nullptr, nullptr}
#define AGES_CROSSFADES(type, label, inputs, outputs, run)                                                  \
    AGES_CROSSFADE(type, label, inputs, outputs, run, 2), AGES_CROSSFADE(type, label, inputs, outputs, run, 3), \
    AGES_CROSSFADE(type, label, inputs, outputs, run, 4), AGES_CROSSFADE(type, label, inputs, outputs, run, 5), \
    AGES_CROSSFADE(type, label, inputs, outputs, run, 6), AGES_CROSSFADE(type, label, inputs, outputs, run, 7), \
    AGES_CROSSFADE(type, label, inputs, outputs, run, 8)
#define AGES_VALUE(type, label, inputs, outputs, T)                                                          \
    {"ages.value." type, "ages.value", type, "Value (" label ")", "Value",                                   \
     "Allows setting a value to output on trigger.", 1, 0, 1, 16, inputs, 4, 3, outputs, no_state_size,      \
     value_init<T>, value_execute<T>, value_reset<T>, nullptr, nullptr}

} // namespace

const OpDesc g_control_ops[21] = {
    AGES_CROSSFADES("float", "Float", kFadeFloatInputs, kFadeFloatOutputs, crossfade_float),
    AGES_CROSSFADES("audio", "Audio", kFadeAudioInputs, kFadeAudioOutputs, crossfade_audio),
    {"ages.mix.switch_ramp", "ages.mix.switch_ramp", "", "Switch And Ramp", "Mix",
     "Uses the switch-and-ramp technique to smooth out pops in audio, when triggered at the moment that a pop "
     "would occur.",
     1, 0, 1, 16, kSwitchInputs, 3, 1, kSwitchOutputs, switch_state_size, switch_init, switch_execute,
     switch_reset, nullptr, nullptr},
    {"ages.mix.interp_to", "ages.mix.interp_to", "", "InterpTo", "Math",
     "Interpolates between the current value and a target value over the specified time.", 1, 0, 1, 16,
     kInterpInputs, 2, 1, kInterpOutputs, interp_state_size, interp_init, interp_execute, interp_reset, nullptr,
     nullptr},
    {"ages.mix.sample_hold", "ages.mix.sample_hold", "", "Sample And Hold", "Mix",
     "Will output a single value of the input audio signal when triggered.", 1, 0, 1, 16, kHoldInputs, 2, 2,
     kHoldOutputs, hold_state_size, hold_init, hold_execute, hold_reset, nullptr, nullptr},
    AGES_VALUE("float", "Float", kValueFloatIn, kValueFloatOut, uint32_t),
    AGES_VALUE("int32", "Int32", kValueIntIn, kValueIntOut, uint32_t),
    AGES_VALUE("bool", "Bool", kValueBoolIn, kValueBoolOut, uint32_t),
    AGES_VALUE("string", "String", kValueStringIn, kValueStringOut, uint64_t),
};

} // namespace gen
} // namespace ag
} // namespace ages
