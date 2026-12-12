// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundDiffuserNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Op functions over a POD state; the all-pass lines are carved for the depth
//    set at construction; reset rebuilds the state.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/long_delay_apf.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr int32_t kMaxNumApfs = 6;
constexpr float kApfLengthsMsec[kMaxNumApfs] = {5.3125f, 1.1458f, 11.5833f, 9.1875f, 1.21f, 7.104167f};

enum { kIn, kDepth, kFeedback };

constexpr OpVertex kInputs[] = {
    audio_vertex("Input Audio", "Incoming Audio"),
    int_vertex("Depth", "1 - 5: The number of filters to use to diffuse the audio. Will not update while running.", 4,
               AGES_AG_VERTEX_CONSTRUCTOR),
    float_vertex("Feedback", "0 - 1: the amount of feedback on each diffuser.", 0.707f),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Output Audio", "Diffuse Audio")};

float feedback_gain(const void* const* inputs)
{
    return dsp::clamp_of(float_in(inputs, kFeedback), 0.0f, 1.0f - dsp::kKindaSmallNumber);
}

struct DiffuserState {
    struct Args {
        float sample_rate;
        int32_t depth;
        float feedback;
    };
    Args args;
    dsp::LongDelayApf apfs[kMaxNumApfs];

    void build(Carver& carver)
    {
        const float samples_per_msec = args.sample_rate / 1000.f;
        for (int32_t i = 0; i < args.depth; ++i)
            apfs[i].init(carver, args.feedback, (int32_t)(samples_per_msec * kApfLengthsMsec[i]));
    }
};

DiffuserState::Args make_args(const Settings& settings, const void* const* inputs, int32_t depth)
{
    return {(float)settings.sample_rate, depth, feedback_gain(inputs)};
}

DiffuserState::Args create_args(const OpCreate& create)
{
    return make_args(*create.settings, create.inputs,
                     dsp::clamp_of(int_in(create.inputs, kDepth), (int32_t)1, kMaxNumApfs));
}

uint64_t diffuser_state_size(const OpCreate& create)
{
    return build_state<DiffuserState>(nullptr, create_args(create));
}

ages_result diffuser_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<DiffuserState>(ctx.state, create_args(create));
    return AGES_OK;
}

void diffuser_reset(const OpContext& ctx)
{
    const int32_t depth = state_of<DiffuserState>(ctx).args.depth;
    build_state<DiffuserState>(ctx.state, make_args(*ctx.settings, ctx.inputs, depth));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

void diffuser_execute(const OpContext& ctx)
{
    DiffuserState& s = state_of<DiffuserState>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    float* out = audio_out(ctx, 0);
    copy_audio(audio_in(ctx.inputs, kIn), out, frames);
    const float feedback = feedback_gain(ctx.inputs);
    for (int32_t i = 0; i < s.args.depth; ++i) {
        s.apfs[i].set_g(feedback);
        s.apfs[i].process_audio(ctx.state, out, out, nullptr, frames);
    }
}

} // namespace

const OpDesc g_op_reverb_diffuser = {
    "ages.reverb.diffuser", "ages.reverb.diffuser", "", "Diffuser", "Reverbs",
    "Applies diffusion to incoming audio.",
    1, 0, 1, 16,
    kInputs, count_of(kInputs), count_of(kOutputs), kOutputs,
    diffuser_state_size, diffuser_init, diffuser_execute, diffuser_reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
