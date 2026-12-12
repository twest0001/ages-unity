// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundMixerNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The node template's registered forms (mono and stereo, 2..8 inputs) are one
//    constant op table; an unconnected input is a silent slot.
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/array_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

constexpr int kMaxInputs = 8;

// Inputs per mixer input: one buffer per channel, then the gain.
template <int kChannels, int kInputs>
void mixer_execute(const OpContext& ctx)
{
    float* previous = static_cast<float*>(ctx.state);
    const int32_t frames = ctx.settings->block_frames;
    for (int i = 0; i < kInputs; ++i) {
        const int base = i * (kChannels + 1);
        const float gain = float_in(ctx.inputs, base + kChannels);
        for (int c = 0; c < kChannels; ++c) {
            const float* in = audio_in(ctx.inputs, base + c);
            float* out = audio_out(ctx, c);
            if (i == 0) dsp::array_fade(in, frames, previous[i], gain, out);
            else dsp::array_mix_in(in, out, frames, previous[i], gain);
        }
        previous[i] = gain;
    }
}

template <int kInputs>
uint64_t mixer_state_size(const OpCreate&)
{
    return kInputs * sizeof(float);
}

template <int kChannels, int kInputs>
ages_result mixer_init(const OpCreate& create, const OpContext& ctx)
{
    float* previous = static_cast<float*>(ctx.state);
    for (int i = 0; i < kInputs; ++i)
        previous[i] = float_in(create.inputs, i * (kChannels + 1) + kChannels);
    for (int c = 0; c < kChannels; ++c) zero_audio(audio_out(ctx, c), ctx.settings->block_frames);
    return AGES_OK;
}

template <int kChannels, int kInputs>
void mixer_reset(const OpContext& ctx)
{
    float* previous = static_cast<float*>(ctx.state);
    for (int i = 0; i < kInputs; ++i) previous[i] = float_in(ctx.inputs, i * (kChannels + 1) + kChannels);
    for (int c = 0; c < kChannels; ++c) zero_audio(audio_out(ctx, c), ctx.settings->block_frames);
}

// ---- vertex data -----------------------------------------------------------------------
#define AGES_MIXER_EACH(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7)

struct MixerNames {
    const char* mono;
    const char* left;
    const char* right;
    const char* channel0;
    const char* channel1;
    const char* gain;
    const char* gain_display;
    const char* gain_description;
};
#define AGES_MIXER_NAMES(i)                                                                              \
    {"In " #i, "In " #i " L", "In " #i " R", "Audio Input #: " #i ", Channel: 0",                        \
     "Audio Input #: " #i ", Channel: 1", "Gain " #i, "Gain " #i " (Lin)", "Gain Input #: " #i},
constexpr MixerNames kNames[kMaxInputs] = {AGES_MIXER_EACH(AGES_MIXER_NAMES)};
#undef AGES_MIXER_NAMES
#undef AGES_MIXER_EACH

constexpr OpVertex gain_vertex(const MixerNames& n)
{
    return {n.gain, n.gain_display, n.gain_description, AGES_AG_TYPE_FLOAT, 0, 0, 0, float_bits(1.0f)};
}

// A mixer with N inputs uses the first N * (channels + 1) entries.
template <int kChannels>
struct MixerInputs {
    OpVertex v[kMaxInputs * (kChannels + 1)];
};

constexpr MixerInputs<1> mono_inputs()
{
    MixerInputs<1> t{};
    for (int i = 0; i < kMaxInputs; ++i) {
        t.v[i * 2] = audio_vertex(kNames[i].mono, kNames[i].channel0);
        t.v[i * 2 + 1] = gain_vertex(kNames[i]);
    }
    return t;
}
constexpr MixerInputs<2> stereo_inputs()
{
    MixerInputs<2> t{};
    for (int i = 0; i < kMaxInputs; ++i) {
        t.v[i * 3] = audio_vertex(kNames[i].left, kNames[i].channel0);
        t.v[i * 3 + 1] = audio_vertex(kNames[i].right, kNames[i].channel1);
        t.v[i * 3 + 2] = gain_vertex(kNames[i]);
    }
    return t;
}

constexpr MixerInputs<1> kMonoInputs = mono_inputs();
constexpr MixerInputs<2> kStereoInputs = stereo_inputs();
constexpr OpVertex kMonoOutputs[] = {audio_vertex("Out", "Summed output for channel: 0")};
constexpr OpVertex kStereoOutputs[] = {
    audio_vertex("Out L", "Summed output for channel: 0"),
    audio_vertex("Out R", "Summed output for channel: 1"),
};

constexpr const char* kDescription = "Will scale input channels by their corresponding gain value and sum them together.";

#define AGES_MIXER_OP(variant, label, channels, table, outputs, n)                                             \
    {"ages.mix.mixer." variant "." #n, "ages.mix.mixer", variant "." #n, label " Mixer (" #n ")", "Mix",       \
     kDescription, 1, 0, 1, 16, table.v, n * (channels + 1), channels, outputs, mixer_state_size<n>,           \
     mixer_init<channels, n>, mixer_execute<channels, n>, mixer_reset<channels, n>, nullptr, nullptr}
#define AGES_MONO(n) AGES_MIXER_OP("mono", "Mono", 1, kMonoInputs, kMonoOutputs, n)
#define AGES_STEREO(n) AGES_MIXER_OP("stereo", "Stereo", 2, kStereoInputs, kStereoOutputs, n)

} // namespace

const OpDesc g_mixer_ops[14] = {
    AGES_MONO(2),   AGES_MONO(3),   AGES_MONO(4),   AGES_MONO(5),   AGES_MONO(6),   AGES_MONO(7),   AGES_MONO(8),
    AGES_STEREO(2), AGES_STEREO(3), AGES_STEREO(4), AGES_STEREO(5), AGES_STEREO(6), AGES_STEREO(7), AGES_STEREO(8),
};

} // namespace gen
} // namespace ag
} // namespace ages
