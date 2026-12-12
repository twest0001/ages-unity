// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundNoiseGenerator.cpp,
//           MetasoundLowFrequencyNoise.cpp, MetasoundPerlinNoiseNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become op functions over POD state; Type of the noise node
//    is read when the node is built, as 5.9 picks its operator class then.
//  - Random numbers come from the track B noise generators and ages::ag::Rng,
//    seeded per node when Seed is -1, so sequences differ from 5.9.
//  - Reset restores the state of a new node (5.9 keeps the low frequency noise
//    history and the Perlin clock).
//  - Names are ours.
//  Kept from 5.9: the float Perlin node clamps X and its offset to positive
//  values; the low frequency noise value and jitter streams share their seed.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/noise.hpp"
#include "epic/dsp/perlin_noise.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

inline uint64_t noise_seed(uint64_t node_seed, int32_t seed)
{
    return seed == -1 ? node_seed : (uint64_t)(uint32_t)seed;
}

// ---- white and pink noise ------------------------------------------------------------------------
enum { kNoiseSeed, kNoiseType };
enum { kPink, kWhite };

struct NoiseState {
    uint64_t node_seed;
    int32_t seed;
    int32_t type;
    dsp::PinkNoise pink; // the white type uses pink.noise

    void restart(int32_t new_seed)
    {
        seed = new_seed;
        const uint64_t value = noise_seed(node_seed, seed);
        pink = dsp::PinkNoise{};
        if (type == kWhite) pink.noise.init(value);
        else pink.init(value);
    }
};
uint64_t noise_state_size(const OpCreate&) { return sizeof(NoiseState); }
ages_result noise_init(const OpCreate& create, const OpContext& ctx)
{
    NoiseState& s = state_of<NoiseState>(ctx);
    s.node_seed = create.seed;
    s.type = int_in(create.inputs, kNoiseType) == kWhite ? kWhite : kPink;
    s.restart(int_in(create.inputs, kNoiseSeed));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    return AGES_OK;
}
void noise_reset(const OpContext& ctx)
{
    state_of<NoiseState>(ctx).restart(int_in(ctx.inputs, kNoiseSeed));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}
void noise_execute(const OpContext& ctx)
{
    NoiseState& s = state_of<NoiseState>(ctx);
    const int32_t seed = int_in(ctx.inputs, kNoiseSeed);
    if (seed != s.seed) s.restart(seed);
    float* out = audio_out(ctx, 0);
    const int32_t frames = ctx.settings->block_frames;
    if (s.type == kWhite) {
        for (int32_t i = 0; i < frames; ++i) out[i] = s.pink.noise.generate();
    } else {
        for (int32_t i = 0; i < frames; ++i) out[i] = s.pink.generate();
    }
}

// ---- low frequency noise ------------------------------------------------------------------------
enum { kRate, kLfSeed, kResetSeed, kSync, kInterpolation, kRateJitter, kStepLimit, kLfMin, kLfMax };
enum { kLfOut, kLfNormalized };
enum { kNoInterpolation, kLinear, kCubic };

struct LfNoiseState {
    uint64_t node_seed;
    Rng values_rng;
    Rng jitter_rng;
    float values[4]; // [2] is the current value
    float phase;
    float random_rate;
    float rate;
    int32_t seed;

    float random_value(float step_limit)
    {
        const float fraction = rng_unit(&values_rng);
        const float previous = values[2];
        const float limit = dsp::clamp_of(step_limit, 0.0f, 1.0f);
        const double lo = dsp::max_of(previous - limit, 0.0f);
        const double hi = dsp::min_of(previous + limit, 1.0f);
        return (float)(lo + (double)fraction * (hi - lo));
    }
    void push(float value)
    {
        values[0] = values[1];
        values[1] = values[2];
        values[2] = values[3];
        values[3] = value;
    }
    float jittered_rate(const OpContext& ctx)
    {
        const float nyquist = ctx.settings->block_rate / 2.0f;
        const float fraction = rng_unit(&jitter_rng);
        const float jitter = dsp::clamp_of(float_in(ctx.inputs, kRateJitter), 0.0f, 1.0f);
        const float centre = float_in(ctx.inputs, kRate);
        const double lo = dsp::max_of(centre - centre * jitter, 0.0f);
        const double hi = dsp::min_of(centre + centre * jitter, nyquist);
        return (float)(lo + (double)fraction * (hi - lo));
    }
    void seed_and_fill(const OpContext& ctx)
    {
        seed = int_in(ctx.inputs, kLfSeed);
        rng_seed(&values_rng, noise_seed(node_seed, seed));
        rng_seed(&jitter_rng, noise_seed(node_seed, seed));
        for (int i = 0; i < 4; ++i) push(random_value(float_in(ctx.inputs, kStepLimit)));
        random_rate = jittered_rate(ctx);
    }
};
uint64_t lf_state_size(const OpCreate&) { return sizeof(LfNoiseState); }
void lf_reset(const OpContext& ctx)
{
    LfNoiseState& s = state_of<LfNoiseState>(ctx);
    for (float& value : s.values) value = 0.0f;
    s.phase = 0.0f;
    s.rate = 0.0f;
    s.seed_and_fill(ctx);
    float_out(ctx, kLfOut) = 0.0f;
    float_out(ctx, kLfNormalized) = 0.0f;
}
ages_result lf_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<LfNoiseState>(ctx).node_seed = create.seed;
    lf_reset(ctx);
    return AGES_OK;
}
void lf_execute(const OpContext& ctx)
{
    LfNoiseState& s = state_of<LfNoiseState>(ctx);
    const float rate = float_in(ctx.inputs, kRate);
    if (!dsp::is_nearly_equal(s.rate, rate)) {
        s.rate = rate;
        s.random_rate = s.jittered_rate(ctx);
    }
    if (trigger_in(ctx.inputs, kSync).num_triggered_in_block()) s.phase = 0.0f;
    if (s.seed != int_in(ctx.inputs, kLfSeed) || trigger_in(ctx.inputs, kResetSeed).num_triggered_in_block())
        s.seed_and_fill(ctx);

    if (s.phase > 1.0f) {
        s.push(s.random_value(float_in(ctx.inputs, kStepLimit)));
        s.phase -= 1.0f;
        s.random_rate = s.jittered_rate(ctx);
    }

    float value;
    switch (int_in(ctx.inputs, kInterpolation)) {
    case kNoInterpolation: value = s.values[2]; break;
    case kLinear: value = dsp::lerp(s.values[2], s.values[3], s.phase); break;
    default: {
        const float mu = s.phase;
        const float mu2 = mu * mu;
        const float a0 = s.values[3] - s.values[2] - s.values[0] + s.values[1];
        const float a1 = s.values[0] - s.values[1] - a0;
        const float a2 = s.values[2] - s.values[0];
        const float a3 = s.values[1];
        value = a0 * mu * mu2 + a1 * mu2 + a2 * mu + a3;
        break;
    }
    }
    float_out(ctx, kLfNormalized) = value;
    float_out(ctx, kLfOut) = dsp::mapped_range_clamped(0.0f, 1.0f, float_in(ctx.inputs, kLfMin),
                                                       float_in(ctx.inputs, kLfMax), value);

    const float nyquist = ctx.settings->block_rate / 2.0f;
    s.phase += dsp::clamp_of(s.random_rate, 0.0f, nyquist) * (1.0f / ctx.settings->block_rate);
}

// ---- Perlin noise --------------------------------------------------------------------------------
enum { kX, kLayers, kOffsetSeed, kPerlinMin, kPerlinMax };
enum { kPerlinOut, kPerlinNormalized };
constexpr int32_t kMaxOctaves = 8;

struct PerlinState {
    int64_t frames_elapsed;
    float offset;
    int32_t x_connected;
};
uint64_t perlin_state_size(const OpCreate&) { return sizeof(PerlinState); }

template <bool kAudio>
void perlin_zero(const OpContext& ctx)
{
    for (int i = 0; i < 2; ++i) {
        if constexpr (kAudio) zero_audio(audio_out(ctx, i), ctx.settings->block_frames);
        else float_out(ctx, i) = 0.0f;
    }
}
template <bool kAudio>
ages_result perlin_init(const OpCreate& create, const OpContext& ctx)
{
    PerlinState& s = state_of<PerlinState>(ctx);
    s.frames_elapsed = 0;
    s.x_connected = input_bound(create, kX);
    s.offset = float_in(create.inputs, kOffsetSeed);
    if (dsp::is_nearly_equal(s.offset, -1.0f)) {
        Rng rng;
        rng_seed(&rng, create.seed);
        s.offset = rng_unit(&rng);
    }
    perlin_zero<kAudio>(ctx);
    return AGES_OK;
}
template <bool kAudio>
void perlin_reset(const OpContext& ctx)
{
    state_of<PerlinState>(ctx).frames_elapsed = 0;
    perlin_zero<kAudio>(ctx);
}

inline float positive(float value, float multiple)
{
    return dsp::clamp_of(value, 1.17549435e-38f / multiple, 3.402823466e+38f / multiple);
}

void perlin_float_execute(const OpContext& ctx)
{
    PerlinState& s = state_of<PerlinState>(ctx);
    s.x_connected = (int32_t)((ctx.bound_inputs >> kX) & 1);
    const float x = s.x_connected ? float_in(ctx.inputs, kX)
                                  : (float)s.frames_elapsed / (float)ctx.settings->sample_rate;
    const int32_t octaves = dsp::clamp_of(int_in(ctx.inputs, kLayers), 1, kMaxOctaves);
    const float sum = positive(s.offset, 2.0f) + positive(x, 2.0f);
    const float noise = dsp::perlin_value_noise_1d(positive(sum, (float)(1u << octaves)), octaves);
    float_out(ctx, kPerlinOut) = dsp::mapped_range_clamped(-1.0f, 1.0f, float_in(ctx.inputs, kPerlinMin),
                                                           float_in(ctx.inputs, kPerlinMax), noise);
    float_out(ctx, kPerlinNormalized) = noise;
    s.frames_elapsed += ctx.settings->block_frames;
}

void perlin_audio_execute(const OpContext& ctx)
{
    PerlinState& s = state_of<PerlinState>(ctx);
    const int32_t frames = ctx.settings->block_frames;
    const int32_t octaves = dsp::clamp_of(int_in(ctx.inputs, kLayers), 1, kMaxOctaves);
    float* normalized = audio_out(ctx, kPerlinNormalized);
    s.x_connected = (int32_t)((ctx.bound_inputs >> kX) & 1);
    if (s.x_connected) {
        dsp::perlin_value_noise_1d_buffer(audio_in(ctx.inputs, kX), s.offset, octaves, normalized, frames);
    } else {
        constexpr int32_t kChunk = 64;
        float time[kChunk];
        const float seconds_per_frame = 1.0f / (float)ctx.settings->sample_rate;
        for (int32_t at = 0; at < frames; at += kChunk) {
            const int32_t n = frames - at < kChunk ? frames - at : kChunk;
            for (int32_t i = 0; i < n; ++i) time[i] = (float)(s.frames_elapsed + at + i) * seconds_per_frame;
            dsp::perlin_value_noise_1d_buffer(time, s.offset, octaves, normalized + at, n);
        }
    }
    const float lo = float_in(ctx.inputs, kPerlinMin);
    const float hi = float_in(ctx.inputs, kPerlinMax);
    float* out = audio_out(ctx, kPerlinOut);
    for (int32_t i = 0; i < frames; ++i) out[i] = dsp::mapped_range_clamped(-1.0f, 1.0f, lo, hi, normalized[i]);
    s.frames_elapsed += frames;
}

// ---- vertex data -----------------------------------------------------------------------------
constexpr OpVertex kNoiseInputs[] = {
    int_vertex("Seed", "Seed for seeding the Random Number Generator, -1 (default) will use current time.", -1),
    enum_vertex("Type", "Type of Noise to Generate.", "ages.enum.noise_type", kPink),
};
constexpr OpVertex kNoiseOutputs[] = {vertex("Audio", "Audio output.", AGES_AG_TYPE_AUDIO)};

constexpr OpVertex kLfInputs[] = {
    float_vertex("Rate", "Rate of each new value in Hz (clamped at BlockRate, same as LFO).", 5.0f),
    int_vertex("Seed", "Value to seed the Random Number Generator (-1 will use system rand())", -1),
    trigger_vertex("Reset Seed", "Resets the seed to what's set in the seed input"),
    trigger_vertex("Sync", "Reset Phase"),
    enum_vertex("Interpolation", "Interpolation algorthm to use (defaults is cubic)", "ages.enum.lf_noise_interp",
                kCubic),
    float_vertex("Rate Jitter", "How much % to randomly add (+/-) to Rate (0..1)", 0.0f),
    float_vertex("Step Limit",
                 "Limit the next (unit) random number in sequence (i.e. 1 no limit, 0.25 max step 25% (+/-) from "
                 "current value",
                 1.0f),
    float_vertex("Min Value", "Minimum output value", 0.0f),
    float_vertex("Max Value", "Maximum output value", 1.0f),
};
constexpr OpVertex kLfOutputs[] = {
    vertex("Out", "Output value scaled (Min Value...Max Value)", AGES_AG_TYPE_FLOAT),
    vertex("Normalized", "Value before scaling (0..1)", AGES_AG_TYPE_FLOAT),
};

constexpr const char* kXText = "Input value to the Perlin function. (Will use internal clock, in seconds, if not "
                               "connected)";
constexpr const char* kLayersText = "Number of layers (or Octaves) of noise to sum";
constexpr OpVertex kPerlinSeed = float_vertex("Seed", "Seed (or offset) into the noise. (-1 will use system rand())",
                                              -1.0f, AGES_AG_VERTEX_CONSTRUCTOR);
constexpr OpVertex kPerlinMinIn = float_vertex("Min Value", "Minimum output value", -1.0f);
constexpr OpVertex kPerlinMaxIn = float_vertex("Max Value", "Maximum output value", 1.0f);
constexpr OpVertex kPerlinAudioInputs[] = {audio_vertex("X", kXText), int_vertex("Layers", kLayersText, 1),
                                           kPerlinSeed, kPerlinMinIn, kPerlinMaxIn};
constexpr OpVertex kPerlinFloatInputs[] = {float_vertex("X", kXText, 0.0f), int_vertex("Layers", kLayersText, 1),
                                           kPerlinSeed, kPerlinMinIn, kPerlinMaxIn};
constexpr const char* kScaledText = "Scaled output based on Min and Max values";
constexpr const char* kNormalizedText = "Normalized output from Perlin function (-1...1)";
constexpr OpVertex kPerlinAudioOutputs[] = {vertex("Output", kScaledText, AGES_AG_TYPE_AUDIO),
                                            vertex("Normalized", kNormalizedText, AGES_AG_TYPE_AUDIO)};
constexpr OpVertex kPerlinFloatOutputs[] = {vertex("Output", kScaledText, AGES_AG_TYPE_FLOAT),
                                            vertex("Normalized", kNormalizedText, AGES_AG_TYPE_FLOAT)};

constexpr EnumEntryDesc kNoiseTypes[] = {{kPink, 0, "Pink", "Pink Noise"}, {kWhite, 0, "White", "White Noise"}};
constexpr EnumEntryDesc kInterpTypes[] = {
    {kNoInterpolation, 0, "None", "None"}, {kLinear, 0, "Linear", "Linear"}, {kCubic, 0, "Cubic", "Cubic"}};

} // namespace

const EnumDesc g_noise_enums[2] = {
    {"ages.enum.noise_type", kNoiseTypes, count_of(kNoiseTypes), 0},
    {"ages.enum.lf_noise_interp", kInterpTypes, count_of(kInterpTypes), 0},
};

const OpDesc g_noise_ops[4] = {
    {"ages.noise.noise", "ages.noise.noise", "", "Noise", "Generators",
     "Noise Generator that produces different types of noise", 1, AGES_AG_OP_SOURCE, 1, 16, kNoiseInputs, 2, 1,
     kNoiseOutputs, noise_state_size, noise_init, noise_execute, noise_reset, nullptr, nullptr},
    {"ages.noise.lf_noise", "ages.noise.lf_noise", "", "Low Frequency Noise", "Generators",
     "Produces random values at a Rate and interpolates between them", 1, 0, 1, 16, kLfInputs, 9, 2, kLfOutputs,
     lf_state_size, lf_init, lf_execute, lf_reset, nullptr, nullptr},
    {"ages.noise.perlin.audio", "ages.noise.perlin", "audio", "Perlin Noise (audio)", "Generators",
     "Generates 1D Perlin \"Value noise\" at audio rate", 1, AGES_AG_OP_SOURCE, 1, 16, kPerlinAudioInputs, 5, 2,
     kPerlinAudioOutputs, perlin_state_size, perlin_init<true>, perlin_audio_execute, perlin_reset<true>, nullptr,
     nullptr},
    {"ages.noise.perlin.float", "ages.noise.perlin", "float", "Perlin Noise (float)", "Generators",
     "Generates 1D Perlin \"Value noise\" at control rate", 1, 0, 1, 16, kPerlinFloatInputs, 5, 2,
     kPerlinFloatOutputs, perlin_state_size, perlin_init<false>, perlin_float_execute, perlin_reset<false>,
     nullptr, nullptr},
};

} // namespace gen
} // namespace ag
} // namespace ages
