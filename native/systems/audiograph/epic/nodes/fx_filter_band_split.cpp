// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundBandsplitterNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Six ops (mono and stereo, 2 to 4 bands) from one template; 5.9 also has a
//    5-band form.
//  - The filter order is an op enum with the 5.9 entries.
//  - Reset rebuilds the state.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/linkwitz_riley_band_splitter.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr char kOrderEnum[] = "ages.enum.band_splitter_filter_order";
constexpr EnumEntryDesc kOrders[] = {
    {0, 0, "TwoPole", "Two Pole"},
    {1, 0, "FourPole", "Four Pole"},
    {2, 0, "SixPole", "Six Pole"},
    {3, 0, "EightPole", "Eight Pole"},
};

constexpr const char* kMonoInputs[] = {"In"};
constexpr const char* kStereoInputs[] = {"In L", "In R"};
constexpr const char* kInputTexts[] = {"Audio Channel: 0", "Audio Channel: 1"};
constexpr const char* kCrossoverNames[] = {"Crossover 0", "Crossover 1", "Crossover 2"};
constexpr const char* kCrossoverTexts[] = {"Crossover Input #: 0", "Crossover Input #: 1", "Crossover Input #: 2"};
constexpr const char* kMonoOutputs[] = {"Band 0 Out", "Band 1 Out", "Band 2 Out", "Band 3 Out"};
constexpr const char* kStereoOutputs[4][2] = {
    {"Band 0 L", "Band 0 R"}, {"Band 1 L", "Band 1 R"}, {"Band 2 L", "Band 2 R"}, {"Band 3 L", "Band 3 R"}};
constexpr const char* kOutputTexts[4][2] = {
    {"Channel 0 Output for Band 0", "Channel 1 Output for Band 0"},
    {"Channel 0 Output for Band 1", "Channel 1 Output for Band 1"},
    {"Channel 0 Output for Band 2", "Channel 1 Output for Band 2"},
    {"Channel 0 Output for Band 3", "Channel 1 Output for Band 3"},
};

// Inputs: the audio channels, Filter Order, Phase Compensate, the crossovers.
// Outputs: band by band, channel by channel.
template <int kChannels, int kBands>
struct Vertices {
    static constexpr int kOrder = kChannels;
    static constexpr int kCompensate = kChannels + 1;
    static constexpr int kFirstCrossover = kChannels + 2;

    OpVertex in[kChannels + 2 + kBands - 1];
    OpVertex out[kBands * kChannels];

    constexpr Vertices() : in{}, out{}
    {
        for (int c = 0; c < kChannels; ++c)
            in[c] = audio_vertex(kChannels == 1 ? kMonoInputs[c] : kStereoInputs[c], kInputTexts[c]);
        in[kOrder] = enum_vertex("Filter Order", "The steepness of the crossover filters.", kOrderEnum, 1);
        in[kCompensate] = bool_vertex(
            "Phase Compensate",
            "Whether or not to phase compensate each band so they can be summed back together correctly.", true);
        for (int i = 0; i < kBands - 1; ++i)
            in[kFirstCrossover + i] = float_vertex(kCrossoverNames[i], kCrossoverTexts[i], (float)(1 + i) * 500.0f);
        for (int b = 0; b < kBands; ++b)
            for (int c = 0; c < kChannels; ++c)
                out[b * kChannels + c] =
                    audio_vertex(kChannels == 1 ? kMonoOutputs[b] : kStereoOutputs[b][c], kOutputTexts[b][c]);
    }
};
template <int kChannels, int kBands>
constexpr Vertices<kChannels, kBands> kVertices{};

dsp::FilterOrder filter_order(int32_t value)
{
    return value >= 0 && value <= 3 ? (dsp::FilterOrder)(value + 1) : dsp::FilterOrder::TwoPole;
}

template <int kChannels, int kBands>
struct SplitState {
    using V = Vertices<kChannels, kBands>;
    struct Args {
        float sample_rate;
        dsp::FilterOrder order;
        int32_t compensate;
        float crossovers[kBands - 1];
    };
    Args args;
    dsp::LinkwitzRileyBandSplitter splitters[kChannels];
    float crossovers[kBands - 1];
    dsp::FilterOrder order;
    int32_t compensate;

    static float clamp_crossover(float hz, float sample_rate)
    {
        const float highest = 0.95f * sample_rate / 2.f;
        return dsp::clamp_of(hz, dsp::min_of(20.f, highest), highest);
    }

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        Args a{};
        a.sample_rate = (float)settings.sample_rate;
        a.order = filter_order(int_in(inputs, V::kOrder));
        a.compensate = bool_in(inputs, V::kCompensate) ? 1 : 0;
        for (int i = 0; i < kBands - 1; ++i)
            a.crossovers[i] = clamp_crossover(float_in(inputs, V::kFirstCrossover + i), a.sample_rate);
        return a;
    }

    void init_splitters()
    {
        for (int c = 0; c < kChannels; ++c)
            splitters[c].init(1, args.sample_rate, order, compensate != 0, crossovers, kBands);
    }

    void build(Carver&)
    {
        order = args.order;
        compensate = args.compensate;
        for (int i = 0; i < kBands - 1; ++i) crossovers[i] = args.crossovers[i];
        init_splitters();
    }
};

template <int kChannels, int kBands>
void split_execute(const OpContext& ctx)
{
    using State = SplitState<kChannels, kBands>;
    using V = typename State::V;
    State& s = state_of<State>(ctx);

    bool moved = false;
    for (int i = 0; i < kBands - 1; ++i) {
        const float hz = State::clamp_crossover(float_in(ctx.inputs, V::kFirstCrossover + i), s.args.sample_rate);
        if (hz != s.crossovers[i]) {
            moved = true;
            s.crossovers[i] = hz;
        }
    }
    const dsp::FilterOrder order = filter_order(int_in(ctx.inputs, V::kOrder));
    const int32_t compensate = bool_in(ctx.inputs, V::kCompensate) ? 1 : 0;
    if (order != s.order || compensate != s.compensate) {
        s.order = order;
        s.compensate = compensate;
        s.init_splitters();
    } else if (moved) {
        for (int c = 0; c < kChannels; ++c) s.splitters[c].set_crossovers(s.crossovers);
    }

    for (int c = 0; c < kChannels; ++c) {
        float* out[kBands];
        for (int b = 0; b < kBands; ++b) out[b] = audio_out(ctx, b * kChannels + c);
        s.splitters[c].process_audio(audio_in(ctx.inputs, c), out, ctx.settings->block_frames);
    }
}

constexpr const char* kDescription = "Will split incoming audio into separate frequency bands.";

template <int kChannels, int kBands>
constexpr OpDesc split_desc(const char* name, const char* variant, const char* display)
{
    using State = SplitState<kChannels, kBands>;
    return OpDesc{
        name, "ages.filter.band_split", variant, display, "Filters", kDescription,
        1, 0, 1, 16,
        kVertices<kChannels, kBands>.in, count_of(kVertices<kChannels, kBands>.in),
        count_of(kVertices<kChannels, kBands>.out), kVertices<kChannels, kBands>.out,
        op_state_size<State, State::make_args>, op_init<State, State::make_args>, split_execute<kChannels, kBands>,
        op_reset<State, State::make_args, kBands * kChannels>, nullptr, nullptr,
    };
}

} // namespace

const EnumDesc g_enum_band_splitter_filter_order = {kOrderEnum, kOrders, count_of(kOrders), 0};

const OpDesc g_op_band_split_mono_2 =
    split_desc<1, 2>("ages.filter.band_split.mono_2", "mono_2", "Mono Band Splitter (2)");
const OpDesc g_op_band_split_mono_3 =
    split_desc<1, 3>("ages.filter.band_split.mono_3", "mono_3", "Mono Band Splitter (3)");
const OpDesc g_op_band_split_mono_4 =
    split_desc<1, 4>("ages.filter.band_split.mono_4", "mono_4", "Mono Band Splitter (4)");
const OpDesc g_op_band_split_stereo_2 =
    split_desc<2, 2>("ages.filter.band_split.stereo_2", "stereo_2", "Stereo Band Splitter (2)");
const OpDesc g_op_band_split_stereo_3 =
    split_desc<2, 3>("ages.filter.band_split.stereo_3", "stereo_3", "Stereo Band Splitter (3)");
const OpDesc g_op_band_split_stereo_4 =
    split_desc<2, 4>("ages.filter.band_split.stereo_4", "stereo_4", "Stereo Band Splitter (4)");

} // namespace fx
} // namespace ag
} // namespace ages
