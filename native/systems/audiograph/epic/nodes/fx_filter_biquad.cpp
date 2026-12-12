// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundBasicFilters.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - FBiquadFilterOperator as op functions over a POD state; vertex data in
//    constant tables; names are ours.
//  - Reset rebuilds the state exactly as construction does.
#include "epic/dsp/filter.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr char kBiquadTypeEnum[] = "ages.enum.biquad_filter_type";

constexpr EnumEntryDesc kBiquadTypes[] = {
    {0, 0, "Lowpass", "Low Pass"},
    {1, 0, "Highpass", "High Pass"},
    {2, 0, "Bandpass", "Band Pass"},
    {3, 0, "Notch", "Notch"},
    {4, 0, "ParametricEQ", "Parametric EQ"},
    {5, 0, "LowShelf", "Low Shelf"},
    {6, 0, "HighShelf", "High Shelf"},
    {7, 0, "AllPass", "All Pass"},
    {8, 0, "ButterworthLowPass", "Butterworth Low Pass"},
    {9, 0, "ButterworthHighPass", "Butterworth High Pass"},
};

enum { kIn, kCutoff, kBandwidth, kGain, kType };
constexpr float kInvalidValue = -1.f;

constexpr OpVertex kInputs[] = {
    audio_vertex("In", "Audio to be processed by the filter."),
    float_vertex("Cutoff Frequency", "Controls cutoff frequency.", 20000.f),
    float_vertex("Bandwidth", "Controls bandwidth when applicable to the current filter type.", 1.89997f),
    OpVertex{"Gain", "Gain (dB)", "Gain applied to the band when in Parametric mode (in decibels).",
             AGES_AG_TYPE_FLOAT, 0, 0, 0, float_bits(0.f)},
    enum_vertex("Type", "Filter type.", kBiquadTypeEnum, 0),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out", "Audio processed by the filter.")};

dsp::BiquadFilterType filter_type(const void* const* inputs)
{
    const int32_t value = int_in(inputs, kType);
    return value >= 0 && value <= 9 ? (dsp::BiquadFilterType)value : dsp::BiquadFilterType::Lowpass;
}

struct BiquadState {
    struct Args {
        float sample_rate;
        dsp::BiquadFilterType type;
    };
    Args args;
    dsp::BiquadFilter filter;
    float previous_frequency;
    float previous_bandwidth;
    float previous_gain_db;
    dsp::BiquadFilterType previous_type;

    void build(Carver&)
    {
        previous_frequency = kInvalidValue;
        previous_bandwidth = kInvalidValue;
        previous_gain_db = kInvalidValue;
        previous_type = args.type;
        filter.init(args.sample_rate, 1, args.type);
    }
};

BiquadState::Args biquad_args(const Settings& settings, const void* const* inputs)
{
    return {(float)settings.sample_rate, filter_type(inputs)};
}

uint64_t biquad_state_size(const OpCreate& create)
{
    return build_state<BiquadState>(nullptr, biquad_args(*create.settings, create.inputs));
}

ages_result biquad_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<BiquadState>(ctx.state, biquad_args(*create.settings, create.inputs));
    return AGES_OK;
}

void biquad_reset(const OpContext& ctx)
{
    build_state<BiquadState>(ctx.state, biquad_args(*ctx.settings, ctx.inputs));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

void biquad_execute(const OpContext& ctx)
{
    BiquadState& s = state_of<BiquadState>(ctx);
    const float max_cutoff = 0.5f * s.args.sample_rate;
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, kCutoff), 0.f, max_cutoff);
    const float bandwidth = dsp::max_of(float_in(ctx.inputs, kBandwidth), 0.f);
    const float gain_db = dsp::clamp_of(float_in(ctx.inputs, kGain), -90.0f, 20.0f);
    const dsp::BiquadFilterType type = filter_type(ctx.inputs);

    if (!dsp::is_nearly_equal(s.previous_frequency, frequency)) {
        s.filter.set_frequency(frequency);
        s.previous_frequency = frequency;
    }
    if (!dsp::is_nearly_equal(s.previous_bandwidth, bandwidth)) {
        s.filter.set_bandwidth(bandwidth);
        s.previous_bandwidth = bandwidth;
    }
    if (!dsp::is_nearly_equal(s.previous_gain_db, gain_db)) {
        s.filter.set_gain_db(gain_db);
        s.previous_gain_db = gain_db;
    }
    if (type != s.previous_type) {
        s.filter.set_type(type);
        s.previous_type = type;
    }
    s.filter.process_audio(audio_in(ctx.inputs, kIn), ctx.settings->block_frames, audio_out(ctx, 0));
}

} // namespace

const EnumDesc g_enum_biquad_filter_type = {kBiquadTypeEnum, kBiquadTypes, count_of(kBiquadTypes), 0};

const OpDesc g_op_filter_biquad = {
    "ages.filter.biquad", "ages.filter.biquad", "", "Biquad Filter", "Filters", "Biquad filter.",
    1, 0, 1, 16,
    kInputs, count_of(kInputs), count_of(kOutputs), kOutputs,
    biquad_state_size, biquad_init, biquad_execute, biquad_reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
