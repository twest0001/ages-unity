// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundSubharmonizerNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Op functions over a POD state; the scratch buffers are carved for the block
//    size; reset rebuilds the state.
//  - The output filters divide by 2^Subharmonic of the clamped value (5.9 uses
//    the raw input there).
// The way 5.9 retunes the output filters after a change is kept: a frequency
// change divides by 2^Subharmonic, a Subharmonic or Octaver Mode change by
// 2^Subharmonic in octaver mode and otherwise only retunes the low-pass, to
// frequency / (Subharmonic + 1).
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/envelope_follower.hpp"
#include "epic/dsp/filter.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"
#include "src/amath.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr int32_t kMinSubharmonic = 1;
constexpr int32_t kMaxSubharmonic = 6;
constexpr float kMinFilterFrequency = 20.f;

enum { kIn, kFrequency, kGain, kSubharmonic, kOctaver };

constexpr OpVertex kInputs[] = {
    audio_vertex("Audio In", "Audio to process"),
    float_vertex("Filter Frequency", "Cutoff Frequency for Lowpass Input and Output Filter to reduce noise, additional Highpass Filter at half frequency.", 80.0f),
    float_vertex("Gain (Lin)", "Output Gain Scalar.", 1.0f),
    int_vertex("Subharmonic", "Which Subharmonic to output, input clamped between 1 and 6.", 1, AGES_AG_VERTEX_ADVANCED),
    bool_vertex("Octaver Mode", "When true, output is sub-octaves; when false, output is subharmonics.", false,
                AGES_AG_VERTEX_ADVANCED),
};
constexpr OpVertex kOutputs[] = {audio_vertex("Audio Out", "Processed audio signal")};

// A square wave a number of zero-crossing periods below the input.
struct Divider {
    uint8_t bitmask;
    uint8_t base;
    uint8_t sign_state;
    uint8_t last_sign;
    uint8_t octaver;
    uint8_t polarity;

    void update(int32_t subharmonic, bool octaver_mode)
    {
        octaver = octaver_mode ? 1 : 0;
        bitmask = (uint8_t)(1 << subharmonic);
        base = (uint8_t)(octaver_mode ? 1 << dsp::min_of(subharmonic + 1, (int32_t)7)
                                      : dsp::min_of(subharmonic + 1, (int32_t)7));
    }

    void process(const float* in, int32_t num, float* out)
    {
        if (octaver) {
            const int32_t mask = base - 1;
            for (int32_t i = 0; i < num; ++i) {
                const uint8_t sign = in[i] > 0.f ? 1 : 0;
                if (last_sign != sign) sign_state = (uint8_t)((sign_state + 1) & mask);
                out[i] = (sign_state & bitmask) ? 1.f : -1.f;
                last_sign = sign;
            }
        } else {
            for (int32_t i = 0; i < num; ++i) {
                const uint8_t sign = in[i] > 0.f ? 1 : 0;
                if (last_sign != sign) {
                    sign_state = (uint8_t)((uint8_t)(sign_state + 1) % base);
                    if (sign_state == 0) polarity = polarity ? 0 : 1;
                }
                out[i] = polarity ? 1.f : -1.f;
                last_sign = sign;
            }
        }
    }
};

struct Params {
    float frequency;
    float gain;
    int32_t subharmonic;
    int32_t octaver;
};

Params read_params(const void* const* inputs, float sample_rate)
{
    return {dsp::clamp_of(float_in(inputs, kFrequency), kMinFilterFrequency, sample_rate * 0.5f),
            dsp::max_of(float_in(inputs, kGain), 0.f),
            dsp::clamp_of(int_in(inputs, kSubharmonic), kMinSubharmonic, kMaxSubharmonic),
            bool_in(inputs, kOctaver) ? 1 : 0};
}

float high_pass_of(float frequency) { return dsp::max_of(kMinFilterFrequency, frequency * 0.5f); }

struct SubState {
    struct Args {
        float sample_rate;
        int32_t block_frames;
        Params params;
    };
    Args args;
    Divider divider;
    dsp::BiquadFilter input_low_pass;
    dsp::BiquadFilter output_low_pass;
    dsp::BiquadFilter output_high_pass;
    dsp::EnvelopeFollower follower;
    Rel<float> scratch_a;
    Rel<float> scratch_b;
    Rel<float> envelope;
    float previous_frequency;
    float previous_gain;
    int32_t previous_subharmonic;
    int32_t previous_octaver;

    static Args make_args(const Settings& settings, const void* const* inputs)
    {
        const float sample_rate = (float)settings.sample_rate;
        return {sample_rate, settings.block_frames, read_params(inputs, sample_rate)};
    }

    void build(Carver& carver)
    {
        const Params& p = args.params;
        scratch_a = carver.take<float>(args.block_frames);
        scratch_b = carver.take<float>(args.block_frames);
        envelope = carver.take<float>(args.block_frames);
        previous_frequency = p.frequency;
        previous_gain = p.gain;
        previous_subharmonic = p.subharmonic;
        previous_octaver = p.octaver;
        divider.update(p.subharmonic, p.octaver != 0);

        const float divisor = amath::exp2((float)p.subharmonic);
        input_low_pass.init(args.sample_rate, 1, dsp::BiquadFilterType::ButterworthLowPass, p.frequency);
        output_low_pass.init(args.sample_rate, 1, dsp::BiquadFilterType::ButterworthLowPass, p.frequency / divisor);
        output_high_pass.init(args.sample_rate, 1, dsp::BiquadFilterType::ButterworthHighPass,
                              high_pass_of(p.frequency) / divisor);

        dsp::EnvelopeFollowerParams params;
        params.sample_rate = args.sample_rate;
        params.num_channels = 1;
        params.attack_msec = 10.f;
        params.release_msec = 100.f;
        params.mode = dsp::PeakMode::Peak;
        params.is_analog = true;
        params.analysis_window_msec = 300.f;
        follower.init(params);
    }

    void update_params(const Params& p)
    {
        if (!dsp::is_nearly_equal(previous_frequency, p.frequency)) {
            const float divisor = amath::exp2((float)p.subharmonic);
            input_low_pass.set_frequency(p.frequency);
            output_low_pass.set_frequency(p.frequency / divisor);
            output_high_pass.set_frequency(high_pass_of(p.frequency) / divisor);
            previous_frequency = p.frequency;
        }
        if (previous_subharmonic != p.subharmonic || previous_octaver != p.octaver) {
            previous_octaver = p.octaver;
            divider.update(p.subharmonic, p.octaver != 0);
            if (p.octaver) {
                const float divisor = amath::exp2((float)p.subharmonic);
                output_low_pass.set_frequency(p.frequency / divisor);
                output_high_pass.set_frequency(high_pass_of(p.frequency) / divisor);
            } else {
                output_low_pass.set_frequency(p.frequency / (float)(p.subharmonic + 1));
            }
            previous_subharmonic = p.subharmonic;
        }
    }
};

void sub_execute(const OpContext& ctx)
{
    SubState& s = state_of<SubState>(ctx);
    const Params p = read_params(ctx.inputs, s.args.sample_rate);
    s.update_params(p);

    const int32_t frames = ctx.settings->block_frames;
    float* a = s.scratch_a.get(ctx.state);
    float* b = s.scratch_b.get(ctx.state);
    float* envelope = s.envelope.get(ctx.state);
    const float* in = audio_in(ctx.inputs, kIn);
    s.follower.process_audio(in, frames, envelope);
    s.input_low_pass.process_audio(in, frames, a);
    s.divider.process(a, frames, b);
    s.output_low_pass.process_audio(b, frames, a);
    s.output_high_pass.process_audio(a, frames, b);
    dsp::array_multiply(b, envelope, a, frames);
    dsp::array_fade(a, frames, s.previous_gain, p.gain, audio_out(ctx, 0));
    s.previous_gain = p.gain;
}

} // namespace

const OpDesc g_op_fx_subharmonizer = {
    "ages.fx.subharmonizer", "ages.fx.subharmonizer", "", "Subharmonizer", "Effects",
    "Creates sub-harmonic or sub-octave square waves that follow the input's level.",
    1, 0, 1, 16,
    kInputs, count_of(kInputs), count_of(kOutputs), kOutputs,
    op_state_size<SubState, SubState::make_args>, op_init<SubState, SubState::make_args>, sub_execute,
    op_reset<SubState, SubState::make_args, 1>, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
