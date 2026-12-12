// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundBasicFilters.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: the ladder, state variable and one-pole filter operators
// as op functions over a POD state; reset rebuilds the state.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/filter.hpp"
#include "epic/dsp/interpolated_one_pole.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr float kInvalidValue = -1.f;

struct RateArgs {
    float sample_rate;
};
RateArgs rate_args(const Settings& settings, const void* const*) { return {(float)settings.sample_rate}; }

constexpr OpVertex kIn0 = audio_vertex("In", "Audio to be processed by the filter.");
constexpr const char* kCutoffText = "Controls cutoff frequency.";
constexpr const char* kResonanceText = "Controls filter resonance.";
constexpr OpVertex kOutput[] = {audio_vertex("Out", "Audio processed by the filter.")};

// ---- ladder ------------------------------------------------------------------------
struct LadderState {
    using Args = RateArgs;
    Args args;
    dsp::LadderFilter filter;
    float previous_frequency;
    float previous_resonance;

    void build(Carver&)
    {
        previous_frequency = kInvalidValue;
        previous_resonance = kInvalidValue;
        filter.init(args.sample_rate, 1);
    }
};

constexpr OpVertex kLadderInputs[] = {
    kIn0,
    float_vertex("Cutoff Frequency", kCutoffText, 20000.f),
    float_vertex("Resonance", kResonanceText, 1.f),
};

void ladder_execute(const OpContext& ctx)
{
    LadderState& s = state_of<LadderState>(ctx);
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, 1), 0.f, 0.5f * s.args.sample_rate);
    const float resonance = dsp::clamp_of(float_in(ctx.inputs, 2), 1.0f, 10.0f);
    if (!dsp::is_nearly_equal(s.previous_frequency, frequency)
        || !dsp::is_nearly_equal(s.previous_resonance, resonance)) {
        s.filter.set_q(resonance);
        s.filter.set_frequency(frequency);
        s.filter.update();
        s.previous_frequency = frequency;
        s.previous_resonance = resonance;
    }
    s.filter.process_audio(audio_in(ctx.inputs, 0), ctx.settings->block_frames, audio_out(ctx, 0));
}

// ---- state variable ----------------------------------------------------------------
struct SvfState {
    using Args = RateArgs;
    Args args;
    dsp::StateVariableFilter filter;
    float previous_frequency;
    float previous_resonance;
    float previous_band_stop;

    void build(Carver&)
    {
        previous_frequency = kInvalidValue;
        previous_resonance = kInvalidValue;
        previous_band_stop = kInvalidValue;
        filter.init(args.sample_rate, 1);
    }
};

constexpr OpVertex kSvfInputs[] = {
    kIn0,
    float_vertex("Cutoff Frequency", kCutoffText, 20000.f),
    float_vertex("Resonance", kResonanceText, 0.f),
    float_vertex("Band Stop Control", "Band stop Control (applied to band stop output).", 0.f),
};
constexpr OpVertex kSvfOutputs[] = {
    audio_vertex("Low Pass Filter", "Low pass filter output."),
    audio_vertex("High Pass Filter", "High pass filter output."),
    audio_vertex("Band Pass", "Band pass filter output."),
    audio_vertex("Band Stop", "Band stop filter output."),
};

void svf_execute(const OpContext& ctx)
{
    SvfState& s = state_of<SvfState>(ctx);
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, 1), 0.f, 0.5f * s.args.sample_rate);
    const float resonance = dsp::clamp_of(float_in(ctx.inputs, 2), 0.f, 10.f);
    const float band_stop = dsp::clamp_of(float_in(ctx.inputs, 3), 0.f, 1.f);
    if (!dsp::is_nearly_equal(s.previous_frequency, frequency)
        || !dsp::is_nearly_equal(s.previous_resonance, resonance)
        || !dsp::is_nearly_equal(s.previous_band_stop, band_stop)) {
        s.filter.set_q(resonance);
        s.filter.set_frequency(frequency);
        s.filter.set_band_stop_control(band_stop);
        s.filter.update();
        s.previous_frequency = frequency;
        s.previous_resonance = resonance;
        s.previous_band_stop = band_stop;
    }
    s.filter.process_audio(audio_in(ctx.inputs, 0), ctx.settings->block_frames, audio_out(ctx, 0), audio_out(ctx, 1),
                           audio_out(ctx, 2), audio_out(ctx, 3));
}

// ---- one pole ----------------------------------------------------------------------
template <typename Filter>
struct OnePoleState {
    using Args = RateArgs;
    Args args;
    Filter filter;

    void build(Carver&) { filter.init(args.sample_rate, 1); }
};
using LpState = OnePoleState<dsp::InterpolatedLpf>;
using HpState = OnePoleState<dsp::InterpolatedHpf>;

constexpr OpVertex kLpInputs[] = {kIn0, float_vertex("Cutoff Frequency", kCutoffText, 20000.f)};
constexpr OpVertex kHpInputs[] = {kIn0, float_vertex("Cutoff Frequency", kCutoffText, 10.f)};

template <typename State>
void one_pole_execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    s.filter.start_frequency_interpolation(dsp::clamp_of(float_in(ctx.inputs, 1), 0.0f, s.args.sample_rate), frames);
    s.filter.process_audio_buffer(audio_in(ctx.inputs, 0), audio_out(ctx, 0), frames);
    s.filter.stop_frequency_interpolation();
}

} // namespace

const OpDesc g_op_filter_ladder = {
    "ages.filter.ladder", "ages.filter.ladder", "", "Ladder Filter", "Filters", "Ladder filter",
    1, 0, 1, 16,
    kLadderInputs, count_of(kLadderInputs), count_of(kOutput), kOutput,
    op_state_size<LadderState, rate_args>, op_init<LadderState, rate_args>, ladder_execute,
    op_reset<LadderState, rate_args, 1>, nullptr, nullptr,
};

const OpDesc g_op_filter_svf = {
    "ages.filter.svf", "ages.filter.svf", "", "State Variable Filter", "Filters", "State Variable filter",
    1, 0, 1, 16,
    kSvfInputs, count_of(kSvfInputs), count_of(kSvfOutputs), kSvfOutputs,
    op_state_size<SvfState, rate_args>, op_init<SvfState, rate_args>, svf_execute,
    op_reset<SvfState, rate_args, 4>, nullptr, nullptr,
};

const OpDesc g_op_filter_onepole_lp = {
    "ages.filter.onepole_lp", "ages.filter.onepole_lp", "", "One-Pole Low Pass Filter", "Filters",
    "One-Pole Low Pass Filter",
    1, 0, 1, 16,
    kLpInputs, count_of(kLpInputs), count_of(kOutput), kOutput,
    op_state_size<LpState, rate_args>, op_init<LpState, rate_args>, one_pole_execute<LpState>,
    op_reset<LpState, rate_args, 1>, nullptr, nullptr,
};

const OpDesc g_op_filter_onepole_hp = {
    "ages.filter.onepole_hp", "ages.filter.onepole_hp", "", "One-Pole High Pass Filter", "Filters",
    "One-Pole High Pass Filter",
    1, 0, 1, 16,
    kHpInputs, count_of(kHpInputs), count_of(kOutput), kOutput,
    op_state_size<HpState, rate_args>, op_init<HpState, rate_args>, one_pole_execute<HpState>,
    op_reset<HpState, rate_args, 1>, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
