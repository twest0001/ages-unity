// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundFlangerNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundRingModNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The flanger and ring modulator operators as op functions over a POD state
//    (the ring modulator has none); reset rebuilds the state.
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/flanger.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

// ---- flanger -----------------------------------------------------------------------
namespace flanger {

enum { kIn, kRate, kDepth, kCenter, kMix };

constexpr OpVertex kInputs[] = {
    audio_vertex("In Audio", "The audio input."),
    float_vertex("Modulation Rate", "The LFO frequency (rate) that varies the delay time, in Hz. Clamped at blockrate.", 0.5f),
    float_vertex("Modulation Depth", "The LFO amplitude (strength) that scales the delay time.", 0.5f),
    float_vertex("Center Delay", "The center delay amount (in milliseconds).", 0.5f),
    float_vertex("Mix Level", "Balance between original and delayed signal (Should be between 0 and 1.0; 0.5 is equal amounts of each and > 0.5 is more delayed signal than non-delayed signal).", 0.5f),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out Audio", "Output audio with flanger effect applied.")};

struct State {
    struct Args {
        float sample_rate;
    };
    Args args;
    dsp::Flanger flanger;

    static Args make_args(const Settings& settings, const void* const*)
    {
        return {(float)settings.sample_rate};
    }
    void build(Carver& carver) { flanger.init(carver, args.sample_rate); }
};

void execute(const OpContext& ctx)
{
    dsp::Flanger& f = state_of<State>(ctx).flanger;
    // The depth is limited by the centre delay, so the centre delay is set first.
    f.set_modulation_rate(float_in(ctx.inputs, kRate));
    f.set_center_delay(float_in(ctx.inputs, kCenter));
    f.set_modulation_depth(float_in(ctx.inputs, kDepth));
    f.set_mix_level(float_in(ctx.inputs, kMix));
    f.process_audio(ctx.state, audio_in(ctx.inputs, kIn), ctx.settings->block_frames, audio_out(ctx, 0));
}

} // namespace flanger

// ---- ring modulator ----------------------------------------------------------------
namespace ring {

enum { kCarrier, kModulator };

constexpr OpVertex kInputs[] = {
    audio_vertex("In Carrier", "The carrier audio signal."),
    audio_vertex("In Modulator", "The modulator audio signal."),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Out Audio", "The modulated audio signal.")};

uint64_t state_size(const OpCreate&) { return 0; }
ages_result init(const OpCreate&, const OpContext&) { return AGES_OK; }
void reset(const OpContext& ctx) { zero_audio(audio_out(ctx, 0), ctx.settings->block_frames); }
void execute(const OpContext& ctx)
{
    dsp::array_multiply(audio_in(ctx.inputs, kCarrier), audio_in(ctx.inputs, kModulator), audio_out(ctx, 0),
                        ctx.settings->block_frames);
}

} // namespace ring

} // namespace

const OpDesc g_op_mod_flanger = {
    "ages.mod.flanger", "ages.mod.flanger", "", "Flanger", "Modulation",
    "Applies a flanger effect to input audio.",
    1, 0, 1, 16,
    flanger::kInputs, count_of(flanger::kInputs), count_of(flanger::kOutputs), flanger::kOutputs,
    op_state_size<flanger::State, flanger::State::make_args>, op_init<flanger::State, flanger::State::make_args>,
    flanger::execute, op_reset<flanger::State, flanger::State::make_args, 1>, nullptr, nullptr,
};

const OpDesc g_op_mod_ring = {
    "ages.mod.ring", "ages.mod.ring", "", "Ring Modulator", "Modulation",
    "Multiplies a carrier signal by a modulator signal.",
    1, 0, 1, 16,
    ring::kInputs, count_of(ring::kInputs), count_of(ring::kOutputs), ring::kOutputs,
    ring::state_size, ring::init, ring::execute, ring::reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
