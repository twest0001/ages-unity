// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundBitcrusherNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundWaveShaperNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The bit crusher and wave shaper operators as op functions over a POD
//    state; reset rebuilds the state.
//  - A Type outside the enum is Sine.
#include "epic/dsp/bit_crusher.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/wave_shaper.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

// ---- bit crusher -------------------------------------------------------------------
namespace crusher {

enum { kIn, kRate, kDepth };

constexpr OpVertex kInputs[] = {
    audio_vertex("Audio", "Incoming audio signal to bitcrush."),
    float_vertex("Sample Rate", "The sampling frequency to downsample the audio to.", 8000.0f),
    float_vertex("Bit Depth", "The bit resolution to reduce the audio to.", 8.0f),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Audio", "The bitcrushed audio signal.")};

float crushed_rate(const void* const* inputs, float sample_rate)
{
    return dsp::clamp_of(float_in(inputs, kRate), 1.0f, sample_rate);
}
float crushed_depth(const void* const* inputs)
{
    return dsp::clamp_of(float_in(inputs, kDepth), 1.0f, dsp::BitCrusher::kMaxBitDepth);
}

struct State {
    struct Args {
        float sample_rate;
        float rate;
        float depth;
    };
    Args args;
    dsp::BitCrusher crusher;
    float previous_rate;
    float previous_depth;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        const float sample_rate = (float)settings.sample_rate;
        return {sample_rate, crushed_rate(inputs, sample_rate), crushed_depth(inputs)};
    }
    void build(Carver&)
    {
        crusher.init(args.sample_rate, 1);
        crusher.set_sample_rate_crush(args.rate);
        crusher.set_bit_depth_crush(args.depth);
        previous_rate = args.rate;
        previous_depth = args.depth;
    }
};

void execute(const OpContext& ctx)
{
    State& s = state_of<State>(ctx);
    const float rate = crushed_rate(ctx.inputs, s.args.sample_rate);
    if (!dsp::is_nearly_equal(s.previous_rate, rate)) {
        s.crusher.set_sample_rate_crush(rate);
        s.previous_rate = rate;
    }
    const float depth = crushed_depth(ctx.inputs);
    if (!dsp::is_nearly_equal(s.previous_depth, depth)) {
        s.crusher.set_bit_depth_crush(depth);
        s.previous_depth = depth;
    }
    s.crusher.process_audio(audio_in(ctx.inputs, kIn), ctx.settings->block_frames, audio_out(ctx, 0));
}

} // namespace crusher

// ---- wave shaper -------------------------------------------------------------------
namespace shaper {

enum { kIn, kAmount, kBias, kGain, kType };

constexpr char kTypeEnum[] = "ages.enum.wave_shaper_type";
constexpr EnumEntryDesc kTypes[] = {
    {0, 0, "Sin", "Sine"},
    {1, 0, "ATan", "Inverse Tangent"},
    {2, 0, "Tanh", "Hyperbolic Tangent"},
    {3, 0, "Cubic", "Cubic Polynomial"},
    {4, 0, "HardClip", "Hard Clip"},
};

constexpr OpVertex kInputs[] = {
    audio_vertex("In", "Audio input."),
    float_vertex("Amount", "The amount of wave shaping to apply.", 1.0f),
    float_vertex("Bias", "DC offset to apply before wave shaping.", 0.0f),
    float_vertex("OutputGain", "The amount of gain to apply after processing.", 1.0f),
    enum_vertex("Type", "Algorithm to use to process the audio.", kTypeEnum, 0),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out", "Audio output.")};

struct State {
    struct Args {
        int32_t unused;
    };
    Args args;
    dsp::WaveShaper shaper;

    static Args make_args(const Settings&, const void* const*) { return {0}; }
    void build(Carver&) { shaper.init(); }
};

void execute(const OpContext& ctx)
{
    dsp::WaveShaper& w = state_of<State>(ctx).shaper;
    const int32_t type = int_in(ctx.inputs, kType);
    w.set_amount(float_in(ctx.inputs, kAmount));
    w.set_bias(float_in(ctx.inputs, kBias));
    w.set_output_gain_linear(float_in(ctx.inputs, kGain));
    w.set_type(type >= 0 && type <= 4 ? (dsp::WaveShaperType)type : dsp::WaveShaperType::Sin);
    w.process_audio(audio_in(ctx.inputs, kIn), audio_out(ctx, 0), ctx.settings->block_frames);
}

} // namespace shaper

} // namespace

const EnumDesc g_enum_wave_shaper_type = {shaper::kTypeEnum, shaper::kTypes, count_of(shaper::kTypes), 0};

const OpDesc g_op_distort_bitcrusher = {
    "ages.distort.bitcrusher", "ages.distort.bitcrusher", "", "Bitcrusher", "Effects",
    "Downsamples and lowers the bit depth of an incoming audio signal.",
    1, 0, 1, 16,
    crusher::kInputs, count_of(crusher::kInputs), count_of(crusher::kOutputs), crusher::kOutputs,
    op_state_size<crusher::State, crusher::State::make_args>, op_init<crusher::State, crusher::State::make_args>,
    crusher::execute, op_reset<crusher::State, crusher::State::make_args, 1>, nullptr, nullptr,
};

const OpDesc g_op_distort_waveshaper = {
    "ages.distort.waveshaper", "ages.distort.waveshaper", "", "WaveShaper", "Effects",
    "Applies a non-linear distortion to an audio signal.",
    1, 0, 1, 16,
    shaper::kInputs, count_of(shaper::kInputs), count_of(shaper::kOutputs), shaper::kOutputs,
    op_state_size<shaper::State, shaper::State::make_args>, op_init<shaper::State, shaper::State::make_args>,
    shaper::execute, op_reset<shaper::State, shaper::State::make_args, 1>, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
