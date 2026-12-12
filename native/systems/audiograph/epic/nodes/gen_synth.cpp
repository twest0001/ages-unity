// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundSuperOscillatorNode.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundAdditiveSynthNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The operator classes become op functions over one POD state; the wave shape
//    of the super oscillator is a stored value, not a variant of generator types.
//  - The super oscillator's voice entropy comes from ages::ag::Rng seeded per
//    node, drawn again from the same seed on reset (5.9 uses the global stream).
//  - The additive synth's sinusoid count is limited to the capacity of the
//    Harmonic Multipliers array.
//  - A base frequency of zero leaves harmonic multipliers unclamped from above
//    without dividing by zero.
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dynamics_processor.hpp"
#include "epic/dsp/sine_wave_table_osc.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"
#include "epic/nodes/gen_oscillators.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

// ---- super oscillator ----------------------------------------------------------------
enum {
    kEnabled,
    kLimit,
    kVoices,
    kFrequency,
    kModulation,
    kDetune,
    kEntropy,
    kBlend,
    kGlide,
    kPulseWidth,
    kWidth // stereo only; Type follows
};

constexpr int32_t kMaxVoices = 16;
constexpr float kPreLimiterGain = 0.707f;

// ELfoWaveshapeType, the values of ages.enum.lfo_shape.
enum { kShapeSine, kShapeSaw, kShapeTriangle, kShapeSquare };

struct Voice {
    float detune_ratio;
    float pan_ratio;
    float entropy_target;
    Phasor phasor;
};

struct SuperState {
    struct Args {
        uint64_t seed;
        int32_t voices;
        int32_t shape;
        uint32_t use_fm;
        int32_t channels;
        int32_t block_frames;
        float sample_rate;
    };
    Args args;
    Voice voices[kMaxVoices];
    Rel<float> scratch;
    dsp::DynamicsProcessor limiter[2];

    // FillGeneratorsArray: a centre voice, then pairs spread above and below it.
    void init_voices()
    {
        Rng rng;
        rng_seed(&rng, args.seed);
        const auto random_bipolar = [&rng]() { return -1.0f + 2.0f * rng_unit(&rng); };

        Voice all[kMaxVoices + 1];
        int32_t count = 0;
        all[count++] = {0.0f, 0.0f, 0.0f, {0.0f, -1.f}};
        const float pairs = (float)((args.voices + 1) / 2);
        for (int32_t i = 0; i < (args.voices + 1) / 2; ++i) {
            const float offset = (pairs - (float)i) / pairs;
            const float pan_sign = (i % 2 == 0) ? 1.f : -1.f;
            const float first = random_bipolar();
            const float second = random_bipolar();
            all[count++] = {offset, offset * pan_sign, first, {offset, -1.f}};
            all[count++] = {-offset, -offset * pan_sign, second, {offset + 0.5f, -1.f}};
        }
        for (int32_t i = 0; i < args.voices; ++i) voices[i] = all[i];
    }

    void build(Carver& carver)
    {
        init_voices();
        scratch = carver.take<float>((uint32_t)args.block_frames);
        for (int32_t c = 0; c < args.channels; ++c) {
            dsp::DynamicsProcessor& d = limiter[c];
            d.init(carver, args.sample_rate, 1);
            d.set_lookahead_msec(5.0f);
            d.set_attack_time(20.0f);
            d.set_release_time(200.0f);
            d.set_threshold(-6.0f);
            d.set_ratio(10.f);
            d.set_output_gain(0.0f);
            d.set_analog_mode(true);
            d.set_peak_mode(dsp::PeakMode::Peak);
            d.set_processing_mode(dsp::DynamicsMode::Compressor);
        }
    }
};

template <int kChannels>
SuperState::Args super_args(const OpCreate& create)
{
    constexpr int kType = kWidth + (kChannels == 2 ? 1 : 0);
    SuperState::Args args = {}; // zeroed, padding included: the state is compared as bytes
    args.seed = create.seed;
    args.voices = dsp::clamp_of(int_in(create.inputs, kVoices), (int32_t)1, kMaxVoices);
    args.shape = int_in(create.inputs, kType);
    args.use_fm = input_bound(create, kModulation) ? 1u : 0u;
    args.channels = kChannels;
    args.block_frames = create.settings->block_frames;
    args.sample_rate = (float)create.settings->sample_rate;
    return args;
}

template <int kChannels>
uint64_t super_state_size(const OpCreate& create)
{
    return build_state<SuperState>(nullptr, super_args<kChannels>(create));
}

template <int kChannels>
ages_result super_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<SuperState>(ctx.state, super_args<kChannels>(create));
    return AGES_OK;
}

template <typename W>
void run_voice(Voice& voice, const GeneratorArgs& args, bool use_fm, W wave)
{
    if (use_fm) generate_block_fm(voice.phasor, args, wave);
    else generate_block(voice.phasor, args, wave);
}

template <int kChannels>
void super_execute(const OpContext& ctx)
{
    SuperState& s = state_of<SuperState>(ctx);
    s.args.use_fm = (uint32_t)((ctx.bound_inputs >> kModulation) & 1);
    const float sample_rate = s.args.sample_rate;
    const int32_t frames = s.args.block_frames;
    const float nyquist = sample_rate / 2.0f;
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, kFrequency), -nyquist, nyquist);
    const float entropy = dsp::clamp_of(float_in(ctx.inputs, kEntropy), 0.f, 1.f);
    const float glide_ease = dsp::get_log_frequency_clamped(float_in(ctx.inputs, kGlide), 0.0f, 1.0f, 1.0f, 0.0001f);
    constexpr float kDetuneClamp = 12.f * 4.f;
    const float detune = dsp::get_frequency_multiplier(
        dsp::clamp_of(float_in(ctx.inputs, kDetune), -kDetuneClamp, kDetuneClamp));
    // MIN_VOLUME_DECIBELS is -160.
    const float blend = dsp::convert_to_linear(dsp::clamp_of(float_in(ctx.inputs, kBlend), -160.0f, 24.f));
    const float pulse_width = dsp::clamp_of(float_in(ctx.inputs, kPulseWidth), 0.01f, 0.99f);

    for (int c = 0; c < kChannels; ++c) zero_audio(audio_out(ctx, c), frames);

    float* scratch = s.scratch.get(ctx.state);
    if (bool_in(ctx.inputs, kEnabled)) {
        GeneratorArgs args;
        args.sample_rate = sample_rate;
        args.glide_ease = glide_ease;
        args.pulse_width = pulse_width;
        args.bipolar = true;
        args.out = scratch;
        args.fm = s.args.use_fm ? audio_in(ctx.inputs, kModulation) : nullptr;
        args.num = frames;
        const bool use_fm = s.args.use_fm != 0;

        for (int32_t i = 0; i < s.args.voices; ++i) {
            Voice& voice = s.voices[i];
            const float spread = 1.f + entropy * voice.entropy_target;
            args.frequency_hz = frequency * amath::pow(amath::pow(detune, spread), voice.detune_ratio);
            switch (s.args.shape) {
            case kShapeSaw: run_voice(voice, args, use_fm, SawPolySmoothWave{}); break;
            case kShapeTriangle: run_voice(voice, args, use_fm, TriangleWave{}); break;
            case kShapeSquare: run_voice(voice, args, use_fm, SquarePolySmoothWave{}); break;
            default: run_voice(voice, args, use_fm, SineTableWave{}); break;
            }

            const float gain = i == 0 ? 1.f : blend;
            if constexpr (kChannels == 1) {
                dsp::array_mix_in(scratch, audio_out(ctx, 0), frames, gain * kPreLimiterGain);
            } else {
                const float width = dsp::clamp_of(float_in(ctx.inputs, kWidth), 0.f, 1.f);
                float left = 0.0f;
                float right = 0.0f;
                dsp::get_stereo_pan(voice.pan_ratio * width, left, right);
                dsp::array_mix_in(scratch, audio_out(ctx, 0), frames, gain * left * kPreLimiterGain);
                dsp::array_mix_in(scratch, audio_out(ctx, 1), frames, gain * right * kPreLimiterGain);
            }
        }
    }

    if (bool_in(ctx.inputs, kLimit)) {
        for (int c = 0; c < kChannels; ++c)
            s.limiter[c].process_audio(ctx.state, audio_out(ctx, c), frames, audio_out(ctx, c));
    }
}

template <int kChannels>
void super_reset(const OpContext& ctx)
{
    const SuperState::Args args = state_of<SuperState>(ctx).args;
    build_state<SuperState>(ctx.state, args);
    for (int c = 0; c < kChannels; ++c) zero_audio(audio_out(ctx, c), args.block_frames);
}

// ---- additive synth ------------------------------------------------------------------
enum { kBaseFrequency, kMultipliers, kAmplitudes, kPhases, kPans };

struct Sinusoid {
    dsp::SineWaveTableOsc osc;
    float previous_multiplier;
};

inline const ArrayHeader& float_array(const void* const* inputs, int i)
{
    return *static_cast<const ArrayHeader*>(inputs[i]);
}

struct AdditiveState {
    struct Args {
        uint32_t capacity;       // sinusoids
        uint32_t phase_capacity; // previous phases: also holds a copy of Phases
        int32_t block_frames;
        float sample_rate;
    };
    Args args;
    uint32_t count;
    float previous_base_frequency;
    Rel<Sinusoid> sinusoids;
    Rel<float> previous_phases;
    Rel<float> scratch;

    void build(Carver& carver)
    {
        sinusoids = carver.take<Sinusoid>(args.capacity);
        previous_phases = carver.take<float>(args.phase_capacity);
        scratch = carver.take<float>((uint32_t)args.block_frames);
    }
};

// CreateSinusoids.
void create_sinusoids(const OpContext& ctx, AdditiveState& s)
{
    const ArrayHeader& multipliers = float_array(ctx.inputs, kMultipliers);
    const ArrayHeader& phases = float_array(ctx.inputs, kPhases);
    const float base = float_in(ctx.inputs, kBaseFrequency);
    Sinusoid* sinusoids = s.sinusoids.get(ctx.state);
    float* previous_phases = s.previous_phases.get(ctx.state);

    s.count = multipliers.count < s.args.capacity ? multipliers.count : s.args.capacity;
    for (uint32_t i = 0; i < s.args.phase_capacity; ++i)
        previous_phases[i] = i < phases.count ? phases.data<float>()[i] : 0.0f;
    s.previous_base_frequency = base;

    for (uint32_t i = 0; i < s.args.capacity; ++i) {
        Sinusoid& sinusoid = sinusoids[i];
        sinusoid = Sinusoid{};
        if (i >= s.count) continue;
        const float multiplier = multipliers.data<float>()[i];
        const float phase = phases.count > 0 ? phases.data<float>()[i % phases.count] : 0.0f;
        sinusoid.previous_multiplier = multiplier;
        sinusoid.osc.init_default();
        sinusoid.osc.init(s.args.sample_rate, multiplier * base, phase / 360.0f);
    }
}

AdditiveState::Args additive_args(const OpCreate& create)
{
    AdditiveState::Args args;
    args.capacity = float_array(create.inputs, kMultipliers).capacity;
    const uint32_t phases = float_array(create.inputs, kPhases).capacity;
    args.phase_capacity = args.capacity > phases ? args.capacity : phases;
    args.block_frames = create.settings->block_frames;
    args.sample_rate = (float)create.settings->sample_rate;
    return args;
}

uint64_t additive_state_size(const OpCreate& create)
{
    return build_state<AdditiveState>(nullptr, additive_args(create));
}

ages_result additive_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<AdditiveState>(ctx.state, additive_args(create));
    create_sinusoids(ctx, state_of<AdditiveState>(ctx));
    return AGES_OK;
}

void additive_execute(const OpContext& ctx)
{
    AdditiveState& s = state_of<AdditiveState>(ctx);
    const int32_t frames = s.args.block_frames;
    float* left = audio_out(ctx, 0);
    float* right = audio_out(ctx, 1);
    zero_audio(left, frames);
    zero_audio(right, frames);

    const ArrayHeader& multipliers = float_array(ctx.inputs, kMultipliers);
    const ArrayHeader& amplitudes = float_array(ctx.inputs, kAmplitudes);
    const ArrayHeader& phases = float_array(ctx.inputs, kPhases);
    const ArrayHeader& pans = float_array(ctx.inputs, kPans);

    const uint32_t wanted = multipliers.count < s.args.capacity ? multipliers.count : s.args.capacity;
    if (wanted != s.count) create_sinusoids(ctx, s);

    Sinusoid* sinusoids = s.sinusoids.get(ctx.state);
    float* previous_phases = s.previous_phases.get(ctx.state);
    float* scratch = s.scratch.get(ctx.state);

    const float nyquist = s.args.sample_rate / 2.0f;
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, kBaseFrequency), 0.0f, nyquist);
    // As in 5.9, once set this stays set for the sinusoids that follow.
    bool update_frequency = false;
    if (!dsp::is_nearly_equal(frequency, s.previous_base_frequency)) {
        s.previous_base_frequency = frequency;
        update_frequency = true;
    }
    const float max_multiplier = frequency > 0.0f ? nyquist / frequency : __builtin_inff();

    for (uint32_t i = 0; i < s.count; ++i) {
        Sinusoid& sinusoid = sinusoids[i];
        const float multiplier = dsp::clamp_of(multipliers.data<float>()[i], 0.0f, max_multiplier);
        if (!dsp::is_nearly_equal(multiplier, sinusoid.previous_multiplier)) {
            sinusoid.previous_multiplier = multiplier;
            update_frequency = true;
        }
        if (update_frequency) sinusoid.osc.set_frequency_hz(frequency * multiplier);

        // Kept from 5.9: a phase is applied in cycles but remembered by its index
        // in Phases, so a shared entry reaches only the first sinusoid using it.
        if (phases.count == 0) {
            if (!dsp::is_nearly_equal(0.0f, previous_phases[i])) {
                previous_phases[i] = 0.0f;
                sinusoid.osc.set_phase(0.0f);
            }
        } else {
            const uint32_t at = i % phases.count;
            const float phase = dsp::clamp_of(phases.data<float>()[at], 0.0f, 360.0f);
            if (!dsp::is_nearly_equal(phase, previous_phases[at])) {
                previous_phases[at] = phase;
                sinusoid.osc.set_phase(phase / 360.0f);
            }
        }

        sinusoid.osc.generate(scratch, frames);

        float left_pan = 1.0f;
        float right_pan = 1.0f;
        if (pans.count > 0) {
            const float fraction = 0.5f * (dsp::clamp_of(pans.data<float>()[i % pans.count], -1.0f, 1.0f) + 1.0f);
            const float angle = 0.5f * dsp::kPi * fraction;
            left_pan = amath::cos(angle);
            right_pan = amath::sin(angle);
        }
        float gain = 1.0f;
        if (amplitudes.count > 0)
            gain = dsp::clamp_of(amplitudes.data<float>()[i % amplitudes.count], 0.0f, 1.0f);
        dsp::array_mix_in(scratch, left, frames, left_pan * gain);
        dsp::array_mix_in(scratch, right, frames, right_pan * gain);
    }
}

void additive_reset(const OpContext& ctx)
{
    AdditiveState& s = state_of<AdditiveState>(ctx);
    create_sinusoids(ctx, s);
    zero_audio(s.scratch.get(ctx.state), s.args.block_frames);
    zero_audio(audio_out(ctx, 0), s.args.block_frames);
    zero_audio(audio_out(ctx, 1), s.args.block_frames);
}

// ---- vertex data ---------------------------------------------------------------------
constexpr OpVertex kEnabledV = bool_vertex("Enabled", "Enable the oscillator.", true);
constexpr OpVertex kLimitV =
    bool_vertex("Limit Output", "Enables an internal limiter to keep output volume in check.", true);
constexpr OpVertex kVoicesV =
    int_vertex("Voices", "[1,16] The number of Oscillators", 3, AGES_AG_VERTEX_CONSTRUCTOR);
constexpr OpVertex kFrequencyV = float_vertex("Frequency", "Base Frequency of Oscillator in Hz.", 440.f);
constexpr OpVertex kModulationV = audio_vertex("Modulation", "Modulation Frequency Input (for doing FM)");
constexpr OpVertex kDetuneV = float_vertex(
    "Detune", "Max pitch offset of any Oscillators in Semitones, up to four octaves. Only oscillators 2+ are detuned",
    -0.25f);
constexpr OpVertex kEntropyV =
    float_vertex("Entropy", "[0,1] Controls how evenly the voices are distributed in pitch", 0.f);
constexpr OpVertex kBlendV =
    float_vertex("Blend", "Volume in decibels of detuned voices, relative to the primary voice", 0.f);
constexpr OpVertex kGlideV = float_vertex(
    "Glide", "The amount of glide to use when changing frequencies. 0.0 = no glide, 1.0 = lots of glide.", 0.f);
constexpr OpVertex kPulseWidthV = float_vertex(
    "Pulse Width", "The Width of the square part of the wave. Only used for square waves.", 0.5f);
constexpr OpVertex kWidthV = float_vertex("Width", "[0,1] Stereo Width of the oscillators", 0.5f);
constexpr OpVertex kTypeV =
    enum_vertex("Type", "Shape of the Oscillator", "ages.enum.lfo_shape", kShapeSine, AGES_AG_VERTEX_CONSTRUCTOR);

constexpr OpVertex kMonoInputs[] = {
    kEnabledV, kLimitV,   kVoicesV, kFrequencyV, kModulationV, kDetuneV,
    kEntropyV, kBlendV,   kGlideV,  kPulseWidthV, kTypeV,
};
constexpr OpVertex kStereoInputs[] = {
    kEnabledV, kLimitV,   kVoicesV, kFrequencyV,  kModulationV, kDetuneV,
    kEntropyV, kBlendV,   kGlideV,  kPulseWidthV, kWidthV,      kTypeV,
};
constexpr OpVertex kMonoOutputs[] = {audio_vertex("Audio", "The output audio")};
constexpr OpVertex kStereoOutputs[] = {audio_vertex("Left", "Left channel output audio"),
                                       audio_vertex("Right", "Right channel output audio")};

constexpr int32_t kFloatArray = AGES_AG_TYPE_ARRAY | AGES_AG_TYPE_FLOAT;
constexpr OpVertex kAdditiveInputs[] = {
    float_vertex("Base Frequency", "Sinusoid frequency that harmonics are based on, clamped to 0.0 - Nyquist.",
                 440.0f),
    vertex("HarmonicMultipliers",
           "Array of float harmonic multipliers that will be applied to the base frequency. Number of sinusoids used "
           "depends on the size of this array. Clamped from 0.0 to a max such that the resulting frequency won't go "
           "above Nyquist.",
           kFloatArray),
    vertex("Amplitudes", "Array of sinusoid amplitudes, clamped to 0.0 - 1.0", kFloatArray),
    vertex("Phases", "Array of sinusoid phases in degrees, clamped to 0.0 - 360.0", kFloatArray),
    vertex("Pan Amounts", "Array of pan amounts (using equal power law; -1.0 is full left, 1.0 is full right).",
           kFloatArray),
};
constexpr OpVertex kAdditiveOutputs[] = {audio_vertex("Out Left Audio", "Left output synthesized audio."),
                                         audio_vertex("Out Right Audio", "Right output synthesized audio.")};

} // namespace

const OpDesc g_synth_ops[3] = {
    {"ages.osc.super.mono", "ages.osc.super", "mono", "SuperOscillator (Mono)", "Generators",
     "Generates audio using multiple internal oscillators.", 1, AGES_AG_OP_SOURCE, 1, 16, kMonoInputs,
     count_of(kMonoInputs), 1, kMonoOutputs, super_state_size<1>, super_init<1>, super_execute<1>, super_reset<1>,
     nullptr, nullptr},
    {"ages.osc.super.stereo", "ages.osc.super", "stereo", "SuperOscillator (Stereo)", "Generators",
     "Generates audio using multiple internal oscillators.", 1, AGES_AG_OP_SOURCE, 1, 16, kStereoInputs,
     count_of(kStereoInputs), 2, kStereoOutputs, super_state_size<2>, super_init<2>, super_execute<2>,
     super_reset<2>, nullptr, nullptr},
    {"ages.osc.additive", "ages.osc.additive", "", "Additive Synth", "Generators",
     "Synthesizes audio output given input array of sinusoids.", 1, AGES_AG_OP_SOURCE, 1, 16, kAdditiveInputs,
     count_of(kAdditiveInputs), 2, kAdditiveOutputs, additive_state_size, additive_init, additive_execute,
     additive_reset, nullptr, nullptr},
};

} // namespace gen
} // namespace ag
} // namespace ages
