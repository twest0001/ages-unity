// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundPlateReverbNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - FPlateReverbOperator as op functions over a POD state; the reverb and the
//    work buffer are carved from it. Vertex data in constant tables; names are ours.
//  - The bypass flag starts false (5.9 leaves it uninitialised).
//  - Reset rebuilds the state exactly as construction does (5.9 only flushes the
//    delay lines).
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/late_reflections_fast.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr int32_t kMaxReverbBufferSize = 512;

enum { kBypass, kInLeft, kInRight, kDry, kWet, kDelayMsec, kGainDb, kBandwidth, kDiffusion, kDampening, kDecay, kDensity };

constexpr OpVertex kInputs[] = {
    bool_vertex("Bypass", "Toggle to bypass the effect and send audio through unaltered.", false),
    audio_vertex("In Left", "Left channel audio input."),
    audio_vertex("In Right", "Right channel audio input."),
    float_vertex("Dry Level", "The level of the dry signal (linear).", 1.0f),
    float_vertex("Wet Level", "The level of the wet signal (linear).", 1.0f),
    float_vertex("Delay (ms)", "Pre-delay before late reflections", 0.0f, AGES_AG_VERTEX_ADVANCED),
    float_vertex("Gain (dB)", "Initial attenuation of audio after it leaves the predelay", 0.0f,
                 AGES_AG_VERTEX_ADVANCED),
    float_vertex("Bandwidth", "Frequency bandwidth of audio going into input diffusers. 0.999 is full bandwidth",
                 0.5f, AGES_AG_VERTEX_ADVANCED),
    float_vertex("Diffusion", "Amount of input diffusion (larger value results in more diffusion)", 0.5f,
                 AGES_AG_VERTEX_ADVANCED),
    float_vertex("Dampening", "The amount of high-frequency dampening in plate feedback paths", 0.5f,
                 AGES_AG_VERTEX_ADVANCED),
    float_vertex("Decay", "The amount of decay in the feedback path. Lower value is larger reverb time.", 0.5f,
                 AGES_AG_VERTEX_ADVANCED),
    float_vertex("Density", "The amount of diffusion in decay path. Larger values is a more dense reverb.", 0.5f,
                 AGES_AG_VERTEX_ADVANCED),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Out Left", "Left channel audio output."),
    audio_vertex("Out Right", "Right channel audio output."),
};

struct PlateState {
    struct Args {
        float sample_rate;
        int32_t block_frames;
    };
    Args args;
    dsp::LateReflectionsFast reverb;
    dsp::LateReflectionsFastSettings current_settings;
    float last_wet_level;
    int32_t was_bypassed;
    Rel<float> work;

    void build(Carver& carver)
    {
        current_settings = dsp::LateReflectionsFastSettings::defaults();
        reverb.init(carver, args.sample_rate, kMaxReverbBufferSize, current_settings);
        last_wet_level = -1.0f;
        was_bypassed = 0;
        work = carver.take<float>((uint32_t)args.block_frames);
    }
};

PlateState::Args plate_args(const Settings& settings) { return {(float)settings.sample_rate, settings.block_frames}; }

uint64_t plate_state_size(const OpCreate& create)
{
    return build_state<PlateState>(nullptr, plate_args(*create.settings));
}

ages_result plate_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<PlateState>(ctx.state, plate_args(*create.settings));
    return AGES_OK;
}

void plate_reset(const OpContext& ctx)
{
    build_state<PlateState>(ctx.state, plate_args(*ctx.settings));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    zero_audio(audio_out(ctx, 1), ctx.settings->block_frames);
}

// The reverb's pre-delay is two seconds long and, with Delay (ms) unbound, none of
// it is ever read back: not saving it takes most of the state.
void plate_state_holes(const OpContext& ctx, StateHoles* out)
{
    const PlateState& s = state_of<PlateState>(ctx);
    s.reverb.state_holes(out, ((ctx.bound_inputs >> kDelayMsec) & 1) == 0);
    out->add(s.work);
}

void update_settings_if_changed(const OpContext& ctx, PlateState& s)
{
    bool changed = false;
    const auto take = [&](int input, float& setting) {
        const float value = float_in(ctx.inputs, input);
        if (value != setting) {
            setting = value;
            changed = true;
        }
    };
    dsp::LateReflectionsFastSettings& c = s.current_settings;
    take(kDelayMsec, c.late_delay_msec);
    take(kGainDb, c.late_gain_db);
    take(kBandwidth, c.bandwidth);
    take(kDiffusion, c.diffusion);
    take(kDampening, c.dampening);
    take(kDecay, c.decay);
    take(kDensity, c.density);
    if (changed) s.reverb.set_settings(c);
}

void plate_execute(const OpContext& ctx)
{
    PlateState& s = state_of<PlateState>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    const float* in_left = audio_in(ctx.inputs, kInLeft);
    const float* in_right = audio_in(ctx.inputs, kInRight);
    float* out_left = audio_out(ctx, 0);
    float* out_right = audio_out(ctx, 1);

    const int32_t bypass = bool_in(ctx.inputs, kBypass) ? 1 : 0;
    if (bypass != s.was_bypassed) {
        if (bypass) s.reverb.flush_audio(ctx.state);
        s.was_bypassed = bypass;
    }
    if (bypass) {
        copy_audio(in_left, out_left, frames);
        copy_audio(in_right, out_right, frames);
        return;
    }

    float* work = s.work.get(ctx.state);
    dsp::array_sum(in_left, in_right, work, frames);
    const float wet = dsp::clamp_of(float_in(ctx.inputs, kWet), 0.0f, 1.0f);
    if (s.last_wet_level >= 0.0f && !dsp::is_nearly_equal(wet, s.last_wet_level))
        dsp::array_fade(work, frames, s.last_wet_level * 0.5f, wet * 0.5f);
    else
        dsp::array_multiply_by_constant_in_place(work, frames, wet * 0.5f);
    s.last_wet_level = wet;

    update_settings_if_changed(ctx, s);
    s.reverb.process_audio(ctx.state, work, frames, 1, out_left, out_right);

    const float dry = dsp::clamp_of(float_in(ctx.inputs, kDry), 0.0f, 1.0f);
    dsp::array_mix_in(in_left, out_left, frames, dry);
    dsp::array_mix_in(in_right, out_right, frames, dry);
}

} // namespace

const OpDesc g_op_reverb_plate = {
    "ages.reverb.plate", "ages.reverb.plate", "", "Plate Reverb (Stereo)", "Reverbs",
    "Plate reverb with configurable early and late reflections.",
    1, 0, 2, 16,
    kInputs, count_of(kInputs), count_of(kOutputs), kOutputs,
    plate_state_size, plate_init, plate_execute, plate_reset, nullptr, nullptr, plate_state_holes,
};

} // namespace fx
} // namespace ag
} // namespace ages
