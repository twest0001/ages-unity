// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundADSREnvelopeNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundADEnvelopeNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The operator template becomes op functions over one POD state.
//  - The per-call TArray of stage frames becomes direct TriggerFrame calls (the
//    three outputs are independent, so the order between them does not matter).
//  - On Attack / Release Triggered are copies of the input triggers (5.9 hands
//    the same reference on).
//  - A negative or NaN stage time counts as zero; a release that would start
//    before the block (negative frames left) starts at frame 0.
//  - A looping audio AD writes its current value on the frame it loops (5.9
//    leaves the previous block's sample there); reset restores a new state.
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

enum { kAttackIn, kReleaseIn, kAttackTime, kDecayTime, kSustain, kReleaseTime,
       kAttackCurve, kDecayCurve, kReleaseCurve, kHardReset };
enum { kOnAttack, kOnDecay, kOnSustain, kOnRelease, kOnDone, kEnvelope };

struct EnvState {
    int32_t index; // -1 when idle
    int32_t attack;
    int32_t decay;
    int32_t release;
    float sustain;
    float attack_curve;
    float decay_curve;
    float release_curve;
    dsp::ExponentialEase ease;
    float starting_value;
    float current_value;
    float value_at_release_start;
    int32_t hard_reset;
    int32_t in_release;
    float sample_rate; // block rate for the float variant
    int32_t block_frames;

    void reset(float in_sample_rate, int32_t in_block_frames)
    {
        index = -1;
        attack = 0;
        decay = 0;
        release = 0;
        sustain = 0.0f;
        attack_curve = 0.0f;
        decay_curve = 0.0f;
        release_curve = 0.0f;
        ease.init(0.f, 0.1f);
        starting_value = 0.0f;
        current_value = 0.0f;
        value_at_release_start = 0.0f;
        hard_reset = 0;
        in_release = 0;
        sample_rate = in_sample_rate;
        block_frames = in_block_frames;
    }
};

struct FloatEnvelope {
    static float sample_rate(const Settings& s) { return s.block_rate; }
    static void clear(const OpContext& ctx) { float_out(ctx, kEnvelope) = 0.f; }

    static void process(const OpContext& ctx, EnvState& s, int32_t start, int32_t end)
    {
        // A block-rate envelope is produced at the top of the block only.
        if (start > 0) return;
        float& out = float_out(ctx, kEnvelope);
        if (s.index == -1) {
            out = 0.0f;
            return;
        }
        if (s.in_release) {
            if (s.index < s.attack + s.decay) {
                s.value_at_release_start = s.current_value;
                s.index = s.attack + s.decay;
            }
        }
        if (s.index < s.attack) {
            const float fraction = (float)++s.index / s.attack;
            const float value = amath::pow(fraction, s.attack_curve);
            s.ease.set_value(s.starting_value + (1.0f - s.starting_value) * value, true);
            s.current_value = s.ease.next_value();
            out = s.current_value;
            if (s.index == s.attack) {
                trigger_out(ctx, kOnDecay).trigger_frame(0);
                if (s.decay == 0) trigger_out(ctx, kOnSustain).trigger_frame(0);
            }
            return;
        }
        const int32_t decay_end = s.attack + s.decay;
        if (s.index < decay_end) {
            const int32_t in_decay = s.index++ - s.attack;
            const float fraction = (float)in_decay / s.decay;
            s.ease.set_value(1.0f - (1.0f - s.sustain) * amath::pow(fraction, s.decay_curve));
            s.current_value = s.ease.next_value();
            out = s.current_value;
            if (s.index == decay_end) trigger_out(ctx, kOnSustain).trigger_frame(0);
        } else if (!s.in_release) {
            s.ease.set_value(s.sustain);
            s.current_value = s.ease.next_value();
            out = s.current_value;
            s.value_at_release_start = out;
        } else if (s.index < s.attack + s.decay + s.release) {
            const int32_t in_release = s.index++ - s.decay - s.attack;
            const float fraction = (float)in_release / s.release;
            s.ease.set_value(s.value_at_release_start * (1.0f - amath::pow(fraction, s.release_curve)));
            s.current_value = s.ease.next_value();
            out = s.current_value;
        } else {
            s.index = -1;
            out = 0.0f;
            trigger_out(ctx, kOnDone).trigger_frame(end);
        }
    }
};

struct AudioEnvelope {
    static float sample_rate(const Settings& s) { return (float)s.sample_rate; }
    static void clear(const OpContext& ctx) { zero_audio(audio_out(ctx, kEnvelope), ctx.settings->block_frames); }

    static void process(const OpContext& ctx, EnvState& s, int32_t start, int32_t end)
    {
        float* out = audio_out(ctx, kEnvelope);
        if (s.index == -1) {
            zero_audio(out, s.block_frames);
            return;
        }
        if (s.in_release) {
            if (s.index <= s.attack + s.decay) {
                s.value_at_release_start = s.current_value;
                s.index = s.attack + s.decay;
            }
        }

        int32_t end_attack = start;
        int32_t end_decay = start;

        const int32_t attack_left = s.attack - s.index;
        if (attack_left > 0) {
            // Two triggers on frame 0 make 5.9 write one sample here.
            const int32_t attack_end = start + attack_left < end ? start + attack_left : end;
            end_attack = attack_end > 1 ? attack_end : 1;
            for (int32_t i = start; i < end_attack; ++i) {
                const float fraction = (float)++s.index / s.attack;
                const float value = amath::pow(fraction, s.attack_curve);
                out[i] = s.starting_value + (1.0f - s.starting_value) * value;
            }
            s.current_value = out[end_attack - 1];
            s.ease.set_value(s.current_value, true);
            if (s.index == s.attack) {
                trigger_out(ctx, kOnDecay).trigger_frame(end_attack);
                if (s.decay == 0) trigger_out(ctx, kOnSustain).trigger_frame(end_attack);
            }
        }

        if (end_attack >= end) return;
        const int32_t decay_samples = s.attack + s.decay;
        const int32_t decay_left = decay_samples - s.index;
        if (decay_left > 0) {
            // start + end_attack, as in 5.9: after a trigger at frame `start` the
            // loop runs that many frames long, and a decay that should end in this
            // block overshoots and never fires On Sustain.
            end_decay = dsp::min_of(start + end_attack + decay_left, end);
            for (int32_t i = end_attack; i < end_decay; ++i) {
                const int32_t in_decay = s.index++ - s.attack;
                const float fraction = (float)in_decay / s.decay;
                s.ease.set_value(1.0f - (1.0f - s.sustain) * amath::pow(fraction, s.decay_curve));
                s.current_value = s.ease.next_value();
                out[i] = s.current_value;
            }
            if (s.index == decay_samples) trigger_out(ctx, kOnSustain).trigger_frame(end_decay);
        }

        if (end_decay >= end) return;
        if (!s.in_release) {
            for (int32_t i = end_decay; i < end; ++i) {
                s.ease.set_value(s.sustain);
                s.current_value = s.ease.next_value();
                s.value_at_release_start = s.current_value;
                out[i] = s.current_value;
            }
            return;
        }

        const int32_t release_left = s.attack + s.decay + s.release - s.index;
        int32_t end_release = dsp::min_of(start + release_left, end);
        if (end_release < 0) end_release = 0;
        for (int32_t i = end_decay; i < end_release; ++i) {
            const int32_t in_release = s.index++ - s.decay - s.attack;
            const float fraction = (float)in_release / s.release;
            const float target =
                (float)(s.value_at_release_start * (1.0 - amath::pow(fraction, s.release_curve)));
            s.ease.set_value(target);
            s.current_value = s.ease.next_value();
            out[i] = s.current_value;
        }
        if (end_release >= end) return;
        s.ease.set_value(0.f);
        for (int32_t i = end_release; i < end; ++i) {
            s.current_value = s.ease.next_value();
            out[i] = s.current_value;
            if (s.ease.is_done()) {
                for (int32_t j = i + 1; j < end; ++j) out[j] = 0.0f;
                s.index = -1;
                trigger_out(ctx, kOnDone).trigger_frame(i);
                break;
            }
        }
    }
};

inline int32_t segment_samples(float sample_rate, double seconds_in, int32_t minimum)
{
    // A quarter of INT32_MAX, so three segments cannot overflow.
    constexpr float kMaxSegment = (float)(INT32_MAX / 4);
    float seconds = (float)seconds_in;
    if (!(seconds > 0.0f)) seconds = 0.0f;
    const float samples = sample_rate * seconds;
    const int32_t count = (int32_t)(samples < kMaxSegment ? samples : kMaxSegment);
    return count > minimum ? count : minimum;
}

void update_params(const OpContext& ctx, EnvState& s)
{
    s.attack = segment_samples(s.sample_rate, time_in(ctx.inputs, kAttackTime), 1);
    s.decay = segment_samples(s.sample_rate, time_in(ctx.inputs, kDecayTime), 0);
    s.sustain = dsp::clamp_of(float_in(ctx.inputs, kSustain), 0.0f, 1.0f);
    s.release = segment_samples(s.sample_rate, time_in(ctx.inputs, kReleaseTime), 0);
    s.attack_curve = dsp::max_of(dsp::kKindaSmallNumber, float_in(ctx.inputs, kAttackCurve));
    s.decay_curve = dsp::max_of(dsp::kKindaSmallNumber, float_in(ctx.inputs, kDecayCurve));
    s.release_curve = dsp::max_of(dsp::kKindaSmallNumber, float_in(ctx.inputs, kReleaseCurve));
    s.hard_reset = bool_in(ctx.inputs, kHardReset) ? 1 : 0;
}

enum class EnvEvent : int32_t { Attack, Release, None };
struct EnvTrigger {
    EnvEvent event;
    int32_t frame;
};

// FTriggerIterator: the attack and release frames of this block, merged.
struct TriggerIterator {
    const Trigger& attack;
    const Trigger& release;
    int32_t frames;
    int32_t attack_index;
    int32_t release_index;
    int32_t next_attack;
    int32_t next_release;

    TriggerIterator(const Trigger& a, const Trigger& r, int32_t block_frames)
        : attack(a), release(r), frames(block_frames), attack_index(0), release_index(0),
          next_attack(block_frames), next_release(block_frames)
    {
        advance(attack, attack_index, next_attack);
        advance(release, release_index, next_release);
    }

    void advance(const Trigger& t, int32_t& index, int32_t& next) const
    {
        next = index < t.num_triggered_in_block() ? t[index++] : frames;
    }

    EnvTrigger next(bool envelope_is_triggered)
    {
        // Same frame: release first if the envelope is running, else attack first.
        if (next_attack == next_release && envelope_is_triggered && next_release < frames) {
            const EnvTrigger info = {EnvEvent::Release, next_release};
            advance(release, release_index, next_release);
            return info;
        }
        if (next_attack <= next_release && next_attack < frames) {
            const EnvTrigger info = {EnvEvent::Attack, next_attack};
            advance(attack, attack_index, next_attack);
            return info;
        }
        if (next_release < frames) {
            const EnvTrigger info = {EnvEvent::Release, next_release};
            advance(release, release_index, next_release);
            return info;
        }
        return {EnvEvent::None, frames};
    }
};

uint64_t env_state_size(const OpCreate&) { return sizeof(EnvState); }

template <typename E>
ages_result env_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<EnvState>(ctx).reset(E::sample_rate(*create.settings), create.settings->block_frames);
    return AGES_OK;
}

template <typename E>
void env_execute(const OpContext& ctx)
{
    EnvState& s = state_of<EnvState>(ctx);
    const Trigger& attack = trigger_in(ctx.inputs, kAttackIn);
    const Trigger& release = trigger_in(ctx.inputs, kReleaseIn);
    trigger_out(ctx, kOnAttack) = attack;
    trigger_out(ctx, kOnRelease) = release;
    trigger_out(ctx, kOnDecay).advance_block();
    trigger_out(ctx, kOnSustain).advance_block();
    trigger_out(ctx, kOnDone).advance_block();

    TriggerIterator iterator(attack, release, s.block_frames);
    EnvTrigger next = iterator.next(s.index != -1);
    if (next.frame > 0) E::process(ctx, s, 0, next.frame);
    while (next.event != EnvEvent::None) {
        const EnvTrigger current = next;
        next = iterator.next(s.index != -1);
        if (current.event == EnvEvent::Attack) {
            update_params(ctx, s);
            s.index = 0;
            s.starting_value = s.hard_reset ? 0 : s.current_value;
            s.ease.set_value(s.starting_value, true);
            s.in_release = 0;
        } else {
            s.in_release = 1;
        }
        E::process(ctx, s, current.frame, next.frame);
    }
}

template <typename E>
void env_reset(const OpContext& ctx)
{
    EnvState& s = state_of<EnvState>(ctx);
    s.reset(E::sample_rate(*ctx.settings), ctx.settings->block_frames);
    E::clear(ctx);
    for (int32_t i = kOnAttack; i <= kOnDone; ++i) clear_trigger(trigger_out(ctx, i));
}

constexpr OpVertex kEnvInputs[] = {
    trigger_vertex("Trigger Attack", "Trigger to start the attack phase of the envelope generator."),
    trigger_vertex("Trigger Release", "Trigger to start the release phase of the envelope generator."),
    time_vertex("Attack Time", "Attack time (seconds) of the envelope. Time to reach 1.0 in the envelope output.",
                0.01f),
    time_vertex("Decay Time",
                "Decay time (seconds) of the envelope. Time to reach the sustain level in the envelope output.", 0.2f),
    float_vertex("Sustain Level", "The sustain level (between 0.0 and 1.0).", 0.5f),
    time_vertex("Release Time",
                "Release time (seconds) of the envelope. Time to reach 0.0 in the envelope output.", 1.0f),
    float_vertex("Attack Curve",
                 "The exponential curve factor of the attack. 1.0 = linear growth, < 1.0 logorithmic growth, > 1.0 "
                 "exponential growth.",
                 1.0f),
    float_vertex("Decay Curve",
                 "The exponential curve factor of the decay. 1.0 = linear decay, < 1.0 exponential decay, > 1.0 "
                 "logorithmic decay.",
                 1.0f),
    float_vertex("Release Curve",
                 "The exponential curve factor of the release. 1.0 = linear release, < 1.0 exponential release, > 1.0 "
                 "logorithmic release.",
                 1.0f),
    bool_vertex("Hard Reset", "Set to true to always reset the envelope level to 0 when triggering.", false),
};

constexpr OpVertex kOnAttackOut =
    trigger_vertex("On Attack Triggered", "Triggers when the envelope attack is triggered.");
constexpr OpVertex kOnDecayOut =
    trigger_vertex("On Decay Triggered", "Triggers when the envelope decay begins and attack is finished.");
constexpr OpVertex kOnSustainOut =
    trigger_vertex("On Sustain Triggered", "Triggers when the envelope sustain begins and attack is finished.");
constexpr OpVertex kOnReleaseOut =
    trigger_vertex("On Release Triggered", "Triggers when the envelope release is triggered.");
constexpr OpVertex kOnDoneOut = trigger_vertex("On Done", "Triggers when the envelope finishes.");

constexpr OpVertex kEnvAudioOutputs[] = {
    kOnAttackOut, kOnDecayOut, kOnSustainOut, kOnReleaseOut, kOnDoneOut,
    audio_vertex("Out Envelope", "The output value of the envelope."),
};
constexpr OpVertex kEnvFloatOutputs[] = {
    kOnAttackOut, kOnDecayOut, kOnSustainOut, kOnReleaseOut, kOnDoneOut,
    vertex("Out Envelope", "The output value of the envelope.", AGES_AG_TYPE_FLOAT),
};

constexpr const char* kEnvDescription =
    "Generates an attack-decay-sustain-release envelope value output when triggered.";

// ---- attack/decay --------------------------------------------------------------------------
enum { kAdTrigger, kAdAttackTime, kAdDecayTime, kAdAttackCurve, kAdDecayCurve, kAdLooping, kAdHardReset };
enum { kAdOnTrigger, kAdOnDone, kAdEnvelope };

struct AdState {
    int32_t index; // -1 when idle
    int32_t attack;
    int32_t decay;
    float attack_curve;
    float decay_curve;
    dsp::ExponentialEase ease;
    float starting_value;
    float current_value;
    int32_t looping;
    int32_t hard_reset;

    void reset()
    {
        index = -1;
        attack = 1;
        decay = 1;
        attack_curve = 0.0f;
        decay_curve = 0.0f;
        starting_value = 0.0f;
        current_value = 0.0f;
        looping = 0;
        hard_reset = 0;
        ease.init(0.f, 0.01f);
    }
};

uint64_t ad_state_size(const OpCreate&) { return sizeof(AdState); }

template <bool kAudio>
void ad_update_params(const OpContext& ctx, AdState& s)
{
    const float rate = kAudio ? (float)ctx.settings->sample_rate : ctx.settings->block_rate;
    const float attack_seconds = (float)time_in(ctx.inputs, kAdAttackTime);
    const float decay_seconds = (float)time_in(ctx.inputs, kAdDecayTime);
    const int32_t attack = truncate_int32(rate * attack_seconds);
    s.attack = attack > 0 ? attack : 0;
    const int32_t decay_least = s.attack ? 0 : 1;
    const int32_t decay = truncate_int32(rate * decay_seconds);
    s.decay = decay > decay_least ? decay : decay_least;
    s.attack_curve = dsp::max_of(float_in(ctx.inputs, kAdAttackCurve), dsp::kKindaSmallNumber);
    s.decay_curve = dsp::max_of(float_in(ctx.inputs, kAdDecayCurve), dsp::kKindaSmallNumber);
    s.looping = bool_in(ctx.inputs, kAdLooping);
    s.hard_reset = bool_in(ctx.inputs, kAdHardReset);
}

// The float form works once per block; one that starts inside a block reads 0.
void ad_next_float(const OpContext& ctx, AdState& s, int32_t start, int32_t end)
{
    float& out = float_out(ctx, kAdEnvelope);
    Trigger& done = trigger_out(ctx, kAdOnDone);
    if (start > 0 || s.index < 0) {
        out = 0.0f;
        return;
    }
    if (s.index < s.attack) {
        if (s.attack > 1) {
            const float fraction = (float)s.index++ / (float)s.attack;
            out = s.starting_value + (1.0f - s.starting_value) * amath::pow(fraction, s.attack_curve);
        } else {
            ++s.index;
            out = 1.0f;
        }
    } else if ((int64_t)s.index < (int64_t)s.attack + (int64_t)s.decay) {
        const int32_t into = s.index++ - s.attack;
        out = 1.0f - amath::pow((float)into / (float)s.decay, s.decay_curve);
    } else if (s.looping) {
        s.index = 0;
        done.trigger_frame(end);
    } else {
        s.index = -1;
        out = 0.0f;
        done.trigger_frame(end);
    }
}

void ad_next_audio(const OpContext& ctx, AdState& s, int32_t start, int32_t end)
{
    float* out = audio_out(ctx, kAdEnvelope);
    Trigger& done = trigger_out(ctx, kAdOnDone);
    if (s.index < 0) {
        zero_audio(out, ctx.settings->block_frames);
        return;
    }
    for (int32_t i = start; i < end; ++i) {
        if (s.index < s.attack) {
            const float fraction = (float)s.index++ / (float)s.attack;
            const float value = amath::pow(fraction, s.attack_curve);
            s.ease.set_value(s.starting_value + (1.0f - s.starting_value) * value);
            s.current_value = s.ease.next_value();
            out[i] = s.current_value;
        } else if ((int64_t)s.index < (int64_t)s.attack + (int64_t)s.decay) {
            const int32_t into = s.index++ - s.attack;
            s.ease.set_value(1.0f - amath::pow((float)into / (float)s.decay, s.decay_curve));
            s.current_value = s.ease.next_value();
            out[i] = s.current_value;
        } else if (s.looping) {
            s.starting_value = 0.0f;
            s.current_value = s.attack ? 0.0f : 1.0f;
            s.index = 0;
            out[i] = s.current_value; // 5.9 leaves last block's sample here
            done.trigger_frame(i);
        } else {
            s.current_value = s.ease.next_value();
            out[i] = s.current_value;
            if (s.ease.is_done()) {
                for (int32_t j = i + 1; j < end; ++j) out[j] = 0.0f;
                s.index = -1;
                done.trigger_frame(i);
                break;
            }
        }
    }
}

template <bool kAudio>
void ad_next(const OpContext& ctx, AdState& s, int32_t start, int32_t end)
{
    if constexpr (kAudio) ad_next_audio(ctx, s, start, end);
    else ad_next_float(ctx, s, start, end);
}

template <bool kAudio>
void ad_zero_output(const OpContext& ctx)
{
    if constexpr (kAudio) zero_audio(audio_out(ctx, kAdEnvelope), ctx.settings->block_frames);
    else float_out(ctx, kAdEnvelope) = 0.0f;
}

template <bool kAudio>
ages_result ad_init(const OpCreate&, const OpContext& ctx)
{
    state_of<AdState>(ctx).reset();
    ad_zero_output<kAudio>(ctx);
    return AGES_OK;
}
template <bool kAudio>
void ad_reset(const OpContext& ctx)
{
    state_of<AdState>(ctx).reset();
    clear_trigger(trigger_out(ctx, kAdOnTrigger));
    clear_trigger(trigger_out(ctx, kAdOnDone));
    ad_zero_output<kAudio>(ctx);
}
template <bool kAudio>
void ad_execute(const OpContext& ctx)
{
    AdState& s = state_of<AdState>(ctx);
    trigger_out(ctx, kAdOnTrigger).advance_block();
    trigger_out(ctx, kAdOnDone).advance_block();
    ad_update_params<kAudio>(ctx, s);
    trigger_in(ctx.inputs, kAdTrigger)
        .execute_block([&](int32_t start, int32_t end) { ad_next<kAudio>(ctx, s, start, end); },
                       [&](int32_t start, int32_t end) {
                           ad_update_params<kAudio>(ctx, s);
                           s.index = 0;
                           s.starting_value = s.hard_reset ? 0.0f : s.current_value;
                           s.ease.set_value(s.starting_value, true);
                           ad_next<kAudio>(ctx, s, start, end);
                           trigger_out(ctx, kAdOnTrigger).trigger_frame(start);
                       });
}

constexpr OpVertex kAdInputs[] = {
    trigger_vertex("Trigger", "Trigger to start the attack phase of the envelope generator."),
    time_vertex("Attack Time", "Attack time of the envelope.", 0.01f),
    time_vertex("Decay Time", "Decay time of the envelope.", 1.0f),
    float_vertex("Attack Curve",
                 "The exponential curve factor of the attack. 1.0 = linear growth, < 1.0 logorithmic growth, > 1.0 "
                 "exponential growth.",
                 1.0f),
    float_vertex("Decay Curve",
                 "The exponential curve factor of the decay. 1.0 = linear decay, < 1.0 exponential decay, > 1.0 "
                 "logarithmic decay.",
                 1.0f),
    bool_vertex("Looping",
                "Set to true to enable looping of the envelope. This will allow the envelope to be an LFO or wave "
                "generator.",
                false),
    bool_vertex("Hard Reset", "Set to true to always reset the envelope level to 0 when triggering.", false),
};
constexpr const char* kAdOnTriggerText = "Triggers when the envelope is triggered.";
constexpr const char* kAdOnDoneText = "Triggers when the envelope finishes or loops back if looping is enabled.";
constexpr const char* kAdEnvelopeText = "The output value of the envelope.";
constexpr OpVertex kAdAudioOutputs[] = {
    trigger_vertex("On Trigger", kAdOnTriggerText), trigger_vertex("On Done", kAdOnDoneText),
    vertex("Out Envelope", kAdEnvelopeText, AGES_AG_TYPE_AUDIO)};
constexpr OpVertex kAdFloatOutputs[] = {
    trigger_vertex("On Trigger", kAdOnTriggerText), trigger_vertex("On Done", kAdOnDoneText),
    vertex("Out Envelope", kAdEnvelopeText, AGES_AG_TYPE_FLOAT)};
constexpr const char* kAdDescription = "Generates an attack-decay envelope value output when triggered.";

} // namespace

const OpDesc g_env_ops[4] = {
    {"ages.env.adsr.audio", "ages.env.adsr", "audio", "ADSR Envelope (Audio)", "Envelopes", kEnvDescription,
     1, 0, 1, 16, kEnvInputs, count_of(kEnvInputs), count_of(kEnvAudioOutputs), kEnvAudioOutputs,
     env_state_size, env_init<AudioEnvelope>, env_execute<AudioEnvelope>, env_reset<AudioEnvelope>, nullptr, nullptr},
    {"ages.env.adsr.float", "ages.env.adsr", "float", "ADSR Envelope (Float)", "Envelopes", kEnvDescription,
     1, 0, 1, 16, kEnvInputs, count_of(kEnvInputs), count_of(kEnvFloatOutputs), kEnvFloatOutputs,
     env_state_size, env_init<FloatEnvelope>, env_execute<FloatEnvelope>, env_reset<FloatEnvelope>, nullptr, nullptr},
    {"ages.env.ad.audio", "ages.env.ad", "audio", "AD Envelope (Audio)", "Envelopes", kAdDescription,
     1, 0, 1, 16, kAdInputs, count_of(kAdInputs), count_of(kAdAudioOutputs), kAdAudioOutputs,
     ad_state_size, ad_init<true>, ad_execute<true>, ad_reset<true>, nullptr, nullptr},
    {"ages.env.ad.float", "ages.env.ad", "float", "AD Envelope (Float)", "Envelopes", kAdDescription,
     1, 0, 1, 16, kAdInputs, count_of(kAdInputs), count_of(kAdFloatOutputs), kAdFloatOutputs,
     ad_state_size, ad_init<false>, ad_execute<false>, ad_reset<false>, nullptr, nullptr},
};

} // namespace gen
} // namespace ag
} // namespace ages
