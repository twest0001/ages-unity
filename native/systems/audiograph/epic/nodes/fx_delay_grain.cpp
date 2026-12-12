// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundGrainDelayNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Op functions over a POD state; reset rebuilds the state.
//  - Max Grain Count is limited to 64.
//  - The three random draws per block come from the op framework's Rng, seeded with the
//    node's seed (5.9 uses the global random stream).
//  - A NaN Max Delay Time means the default; it is limited to 1000 s.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/grain_delay.hpp"
#include "epic/nodes/fx_common.hpp"
#include "epic/nodes/fx_ops.hpp"

namespace ages {
namespace ag {
namespace fx {

namespace {

constexpr int32_t kMaxGrains = 64;
constexpr float kDefaultMaxDelaySeconds = 2.0f;
constexpr float kMaxMaxDelaySeconds = 1000.0f;

enum {
    kIn, kSpawn, kDelay, kDelayRange, kDuration, kDurationRange, kShift, kShiftRange, kEnvelope, kMaxCount, kFeedback,
    kMaxDelayTime
};

constexpr char kEnvelopeEnum[] = "ages.enum.grain_envelope";
constexpr EnumEntryDesc kEnvelopes[] = {
    {0, 0, "Gaussian", "Gaussian"},
    {1, 0, "Triangle", "Triangle"},
    {2, 0, "DownwardTriangle", "Downward Triangle"},
    {3, 0, "UpwardTriangle", "Upward Triangle"},
    {4, 0, "ExponentialDecay", "Exponential Decay"},
    {5, 0, "ExponentialAttack", "Exponential Attack"},
};

constexpr OpVertex kInputs[] = {
    audio_vertex("In Audio", "Audio buffer input to be grain delayed."),
    trigger_vertex("Grain Spawn", "Spawns a new grain of audio."),
    float_vertex("Grain Delay", "The delay of the next spawned grain (in milliseconds) between 0 and the maximum delay.", 128.0f),
    float_vertex("Grain Delay Range", "A random grain offset (in milliseconds) before and after the grain delay.", 0.0f),
    float_vertex("Grain Duration", "The duration of the next spawned grain (in milliseconds).", 128.0f),
    float_vertex("Grain Duration Range", "A random grain duration range (in milliseconds) before and after the grain delay.", 0.0f),
    float_vertex("Pitch Shift", "A pitch value (in semitones) to change the grain pitch of all rendering grains.", 0.0f),
    float_vertex("Pitch Shift Range", "A random pitch shift delta (in semitones) randomly chosen when a grain is spawned.", 0.0f),
    enum_vertex("Grain Envelope", "The type of envelope to use for the grains.", kEnvelopeEnum, 0),
    int_vertex("Max Grain Count", "The maximum number of grains to render at a time (between 1 and 64). More grains will cost more CPU and potentially clip.", 16),
    float_vertex("Feedback Amount", "The amount of feedback of each grain. The grain delay will feed its audio output back into itself.", 0.0f),
    time_vertex("Max Delay Time", "The maximum amount of time to delay the audio.", 2.0,
                AGES_AG_VERTEX_CONSTRUCTOR | AGES_AG_VERTEX_ADVANCED),
};
constexpr OpVertex kOutputs[] = {
    audio_vertex("Out Audio", "Output audio buffer which has been grain-delayed."),
};

dsp::GrainEnvelopeType envelope_type(const void* const* inputs)
{
    const int32_t value = int_in(inputs, kEnvelope);
    return value >= 0 && value <= 5 ? (dsp::GrainEnvelopeType)value : dsp::GrainEnvelopeType::Gaussian;
}

struct GrainState {
    struct Args {
        uint64_t seed;
        float sample_rate;
        float max_delay_seconds;
        float shift;
        dsp::GrainEnvelopeType envelope;
    };
    Args args;
    dsp::GrainDelay grains;
    Rng random;
    float previous_shift;
    dsp::GrainEnvelopeType previous_envelope;

    void build(Carver& carver)
    {
        grains.init(carver, args.sample_rate, args.max_delay_seconds);
        rng_seed(&random, args.seed);
        previous_envelope = args.envelope;
        previous_shift = dsp::GrainDelay::clamp_pitch_shift(args.shift);
        grains.set_envelope(previous_envelope);
        grains.set_base_pitch_shift_ratio(dsp::GrainDelay::pitch_shift_frame_ratio(previous_shift));
    }

    // FMath::RandRange(-half, half).
    float spread(float range)
    {
        const float low = -0.5f * range;
        const float high = 0.5f * range;
        return low + (high - low) * rng_unit(&random);
    }
};

GrainState::Args make_args(const Settings& settings, const void* const* inputs, uint64_t seed, float max_seconds)
{
    return {seed, (float)settings.sample_rate, max_seconds, float_in(inputs, kShift), envelope_type(inputs)};
}

GrainState::Args create_args(const OpCreate& create)
{
    float seconds = (float)time_in(create.inputs, kMaxDelayTime);
    if (dsp::is_nan(seconds)) seconds = kDefaultMaxDelaySeconds;
    return make_args(*create.settings, create.inputs, create.seed,
                     dsp::clamp_of(seconds, 0.0f, kMaxMaxDelaySeconds));
}

uint64_t grain_state_size(const OpCreate& create) { return build_state<GrainState>(nullptr, create_args(create)); }

ages_result grain_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<GrainState>(ctx.state, create_args(create));
    return AGES_OK;
}

void grain_reset(const OpContext& ctx)
{
    const GrainState::Args args = state_of<GrainState>(ctx).args;
    build_state<GrainState>(ctx.state,
                            make_args(*ctx.settings, ctx.inputs, args.seed, args.max_delay_seconds));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

void grain_execute(const OpContext& ctx)
{
    GrainState& s = state_of<GrainState>(ctx);
    dsp::GrainDelay& grains = s.grains;
    grains.set_max_grains(dsp::clamp_of(int_in(ctx.inputs, kMaxCount), (int32_t)1, kMaxGrains));

    const dsp::GrainEnvelopeType envelope = envelope_type(ctx.inputs);
    if (s.previous_envelope != envelope) {
        s.previous_envelope = envelope;
        grains.set_envelope(envelope);
    }
    const float shift = float_in(ctx.inputs, kShift);
    const float clamped_shift = dsp::GrainDelay::clamp_pitch_shift(shift);
    if (!dsp::is_nearly_equal(s.previous_shift, clamped_shift)) {
        s.previous_shift = clamped_shift;
        grains.set_base_pitch_shift_ratio(dsp::GrainDelay::pitch_shift_frame_ratio(clamped_shift));
    }
    const float delay = grains.clamp_delay_msec(float_in(ctx.inputs, kDelay));
    grains.set_feedback_amount(dsp::clamp_of(float_in(ctx.inputs, kFeedback), 0.0f, 1.0f));

    // One set of values for all the grains spawned in this block. The draws are
    // made in this order whether or not any grain is spawned.
    const float duration = grains.clamp_duration_msec(float_in(ctx.inputs, kDuration)
                                                      + s.spread(float_in(ctx.inputs, kDurationRange)));
    const float new_delay = grains.clamp_delay_msec(delay + s.spread(float_in(ctx.inputs, kDelayRange)));
    // As in 5.9 the grain's own offset includes Pitch Shift, which the base
    // ratio applies too.
    const float new_shift =
        dsp::GrainDelay::clamp_pitch_shift(shift + s.spread(float_in(ctx.inputs, kShiftRange)));
    const float offset = dsp::GrainDelay::pitch_shift_frame_ratio(new_shift);

    const Trigger& spawn = trigger_in(ctx.inputs, kSpawn);
    const int32_t num_spawns = spawn.num_triggered_in_block();
    const int32_t frames = ctx.settings->block_frames;
    const int32_t last = frames - 1;
    const float* in = audio_in(ctx.inputs, kIn);
    float* out = audio_out(ctx, 0);

    // The 5.9 segmentation: each segment includes its end frame, so a frame that
    // a grain is spawned on is processed twice.
    int32_t current = 0;
    int32_t next = 0;
    int32_t index = 0;
    int32_t next_spawn = 0;
    while (next < last) {
        next_spawn = index < num_spawns ? spawn[index] : frames << 1;
        next = dsp::min_of(next_spawn, last);
        if (current != next) {
            grains.synthesize_audio(ctx.state, current, next, in, out);
            current = next;
        }
        if (current == next_spawn) {
            ++index;
            grains.spawn_grain(new_delay, duration, offset);
        }
    }
}

} // namespace

const EnumDesc g_enum_grain_envelope = {kEnvelopeEnum, kEnvelopes, count_of(kEnvelopes), 0};

const OpDesc g_op_delay_grain = {
    "ages.delay.grain", "ages.delay.grain", "", "Grain Delay", "Delays",
    "Delays and pitches grains of audio.",
    1, 0, 1, 16,
    kInputs, count_of(kInputs), count_of(kOutputs), kOutputs,
    grain_state_size, grain_init, grain_execute, grain_reset, nullptr, nullptr,
};

} // namespace fx
} // namespace ag
} // namespace ages
