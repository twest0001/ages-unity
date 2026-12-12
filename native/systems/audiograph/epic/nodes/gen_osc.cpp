// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundOscillatorNodes.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundOscillators.h
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h (FSinOsc2DRotation)
//           Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h (FastAsin)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The operator class templates become op functions over one POD state; the
//    generator is chosen by a stored type instead of a template instantiation.
//  - Type is a constructor input: 5.9 reads it only when it builds the operator.
//  - FSinOsc2DRotation runs its four lanes as scalar code with amath sin/cos, its
//    rotation step in locals.
//  - As in 5.9, the phase offset given at construction is used as a raw phase
//    (degrees, wrapped to a cycle); Sync and reset use degrees / 360.
//  - Kept from 5.9: the Bhaskara type emits the inverted sine.
//  - A wavetable lookup at a NaN phase reads entry 0 (5.9 would read out of range).
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/dsp_math.hpp"
#include "epic/dsp/sine_wave_table_osc.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"
#include "epic/nodes/gen_oscillators.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

enum { kEnabled, kBiPolar, kFrequency, kModulation, kSync, kPhaseOffset, kGlide, kType, kPulseWidth };

enum class Wave : int32_t { Sine, Saw, Square, Triangle };

// ESineGenerationType; the saw, square and triangle types are 0 PolySmooth, 1 Trivial.
enum { kRotation, kSinf, kBhaskara, kWavetable };
enum { kPolySmooth, kTrivial };

// FSinOsc2DRotation, the four SIMD lanes written out.
struct Rotator {
    float quad_dx;
    float quad_dy;
    float last_phase_per_sample;
    float last_phase;

    void init(float starting_phase_radians)
    {
        quad_dx = 0.0f;
        quad_dy = 0.0f;
        last_phase_per_sample = -1;
        last_phase = starting_phase_radians;
    }

    void generate(float sample_rate, float frequency, float* out, int32_t count)
    {
        const float per_sample = (frequency * (2 * dsp::kPi)) / sample_rate;
        if (last_phase_per_sample != per_sample) {
            quad_dx = amath::cos(per_sample * 4);
            quad_dy = amath::sin(per_sample * 4);
            last_phase_per_sample = per_sample;
        }
        // In locals: the stores through `out` could alias the members.
        const float dx = quad_dx, dy = quad_dy;
        while (count > 0) {
            float x[4], y[4];
            for (int lane = 0; lane < 4; ++lane) {
                const float phase = last_phase + lane * per_sample;
                x[lane] = amath::cos(phase);
                y[lane] = amath::sin(phase);
            }
            const int32_t block = count > 480 ? 480 : count;
            for (int32_t quad = block >> 2; quad; --quad) {
                for (int lane = 0; lane < 4; ++lane) {
                    out[lane] = y[lane];
                    const float new_x = dx * x[lane] - dy * y[lane];
                    const float new_y = dy * x[lane] + dx * y[lane];
                    x[lane] = new_x;
                    y[lane] = new_y;
                }
                out += 4;
            }
            for (int32_t i = 0; i < (block & 3); ++i) out[i] = y[i];

            float radians = last_phase + (float)block * per_sample;
            radians -= dsp::floor_of(radians / (2 * dsp::kPi)) * (2 * dsp::kPi);
            last_phase = radians;
            count -= block;
        }
    }
};

// ---- the audio-rate oscillators ----------------------------------------------------
struct OscState {
    struct Args {
        float phase_offset; // degrees, as given at construction
        int32_t type;
        uint32_t use_fm;
    };
    Args args;
    Phasor phasor;
    Rotator rotator;

    bool uses_rotator(Wave wave) const { return wave == Wave::Sine && !args.use_fm && args.type == kRotation; }

    void set_phase(float linear_phase)
    {
        phasor.phase = linear_phase;
        phasor.current_freq = -1.f;
        rotator.init(dsp::kTwoPi * linear_phase);
    }
    void build(Carver&) { set_phase(args.phase_offset); }

    // ResetPhase.
    void reset_phase(float degrees) { set_phase(dsp::clamp_of(degrees, 0.f, 360.f) / 360.f); }
};

template <typename W>
void run_wave(OscState& s, const GeneratorArgs& args, W wave)
{
    if (s.args.use_fm) generate_block_fm(s.phasor, args, wave);
    else generate_block(s.phasor, args, wave);
}

template <Wave kWave>
void generate(const OpContext& ctx, OscState& s, int32_t start, int32_t end, float frequency, float glide_ease)
{
    const int32_t num = end - start;
    if (!bool_in(ctx.inputs, kEnabled) || num <= 0) return;

    GeneratorArgs args;
    args.sample_rate = (float)ctx.settings->sample_rate;
    args.frequency_hz = frequency;
    args.glide_ease = glide_ease;
    args.pulse_width = 0.f;
    args.bipolar = bool_in(ctx.inputs, kBiPolar);
    args.out = audio_out(ctx, 0) + start;
    args.fm = s.args.use_fm ? audio_in(ctx.inputs, kModulation) + start : nullptr;
    args.num = num;

    if constexpr (kWave == Wave::Sine) {
        if (s.uses_rotator(kWave)) {
            s.rotator.generate(args.sample_rate, args.frequency_hz, args.out, num);
            if (!args.bipolar) dsp::convert_bipolar_buffer_to_unipolar(args.out, num);
            return;
        }
        // 5.9: with FM, any type but Bhaskara and Wavetable is Sinf.
        if (s.args.type == kBhaskara) run_wave(s, args, BhaskaraWave{});
        else if (s.args.type == kWavetable) run_wave(s, args, SineTableWave{});
        else run_wave(s, args, SinfWave{});
    } else if constexpr (kWave == Wave::Saw) {
        // 5.9 falls back to the trivial saw for an unknown type.
        if (s.args.type == kPolySmooth) run_wave(s, args, SawPolySmoothWave{});
        else run_wave(s, args, SawWave{});
    } else if constexpr (kWave == Wave::Square) {
        args.pulse_width = dsp::clamp_of(float_in(ctx.inputs, kPulseWidth - 0), 0.0f, 1.0f);
        if (s.args.type == kPolySmooth) run_wave(s, args, SquarePolySmoothWave{});
        else run_wave(s, args, SquareWave{});
    } else {
        // Both triangle types are the same generator in 5.9.
        run_wave(s, args, TriangleWave{});
    }
}

OscState::Args osc_args(const OpCreate& create)
{
    return {float_in(create.inputs, kPhaseOffset), int_in(create.inputs, kType),
            input_bound(create, kModulation) ? 1u : 0u};
}

uint64_t osc_state_size(const OpCreate& create) { return build_state<OscState>(nullptr, osc_args(create)); }

ages_result osc_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<OscState>(ctx.state, osc_args(create));
    return AGES_OK;
}

template <Wave kWave>
void osc_execute(const OpContext& ctx)
{
    OscState& s = state_of<OscState>(ctx);
    s.args.use_fm = (uint32_t)((ctx.bound_inputs >> kModulation) & 1);
    const float nyquist = (float)ctx.settings->sample_rate / 2.0f;
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, kFrequency), -nyquist, nyquist);
    const float glide_ease = dsp::get_log_frequency_clamped(float_in(ctx.inputs, kGlide), 0.0f, 1.0f, 1.0f, 0.0001f);
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);

    trigger_in(ctx.inputs, kSync).execute_block(
        [&](int32_t start, int32_t end) { generate<kWave>(ctx, s, start, end, frequency, glide_ease); },
        [&](int32_t start, int32_t end) {
            s.reset_phase(float_in(ctx.inputs, kPhaseOffset));
            generate<kWave>(ctx, s, start, end, frequency, glide_ease);
        });
}

void osc_reset(const OpContext& ctx)
{
    state_of<OscState>(ctx).reset_phase(float_in(ctx.inputs, kPhaseOffset));
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
}

// ---- LFO (block rate) ----------------------------------------------------------------
enum { kLfoFrequency, kLfoShape, kLfoMin, kLfoMax, kLfoSync, kLfoPhaseOffset, kLfoPulseWidth };
enum { kShapeSine, kShapeSaw, kShapeTriangle, kShapeSquare };

struct LfoState {
    float phase;
};

void lfo_reset_phase(LfoState& s, const void* const* inputs)
{
    s.phase = dsp::clamp_of(float_in(inputs, kLfoPhaseOffset), 0.f, 360.f) / 360.f;
}

uint64_t lfo_state_size(const OpCreate&) { return sizeof(LfoState); }

ages_result lfo_init(const OpCreate& create, const OpContext& ctx)
{
    lfo_reset_phase(state_of<LfoState>(ctx), create.inputs);
    return AGES_OK;
}

void lfo_execute(const OpContext& ctx)
{
    LfoState& s = state_of<LfoState>(ctx);
    const float block_rate = ctx.settings->block_rate;
    const float nyquist = block_rate / 2.f;
    const float frequency = dsp::clamp_of(float_in(ctx.inputs, kLfoFrequency), 0.f, nyquist);
    const float delta = frequency * (1.f / block_rate);

    GeneratorArgs args{};
    args.sample_rate = block_rate;
    args.frequency_hz = frequency;
    args.pulse_width = dsp::clamp_of(float_in(ctx.inputs, kLfoPulseWidth), 0.f, 1.f);
    args.bipolar = true;

    if (trigger_in(ctx.inputs, kLfoSync).is_triggered_in_block()) lfo_reset_phase(s, ctx.inputs);
    wrap_phase(s.phase);

    float value = 0.f;
    switch (int_in(ctx.inputs, kLfoShape)) {
    case kShapeSine: value = SineTableWave{}(s.phase, delta, args); break;
    case kShapeSaw: value = SawPolySmoothWave{}(s.phase, delta, args); break;
    case kShapeTriangle: value = TriangleWave{}(s.phase, delta, args); break;
    case kShapeSquare: value = SquarePolySmoothWave{}(s.phase, delta, args); break;
    default: break;
    }
    float_out(ctx, 0) = dsp::mapped_range_clamped(-1.0f, 1.0f, float_in(ctx.inputs, kLfoMin),
                                                  float_in(ctx.inputs, kLfoMax), value);
    s.phase += delta;
}

void lfo_reset(const OpContext& ctx)
{
    lfo_reset_phase(state_of<LfoState>(ctx), ctx.inputs);
    float_out(ctx, 0) = 0.f;
}

// ---- vertex data ----------------------------------------------------------------------
constexpr OpVertex kEnabled0 = bool_vertex("Enabled", "Enable the oscillator.", true);
constexpr OpVertex kBiPolar0 = bool_vertex("Bi Polar", "If the output is Bi-Polar (-1..1) or Uni-Polar (0..1)", true);
constexpr OpVertex kFrequency0 = float_vertex("Frequency", "Base Frequency of Oscillator in Hz.", 440.f);
constexpr OpVertex kModulation0 = audio_vertex("Modulation", "Modulation Frequency Input (for doing FM)");
constexpr OpVertex kSync0 = trigger_vertex("Sync", "Phase Reset");
constexpr OpVertex kPhaseOffset0 = float_vertex("Phase Offset", "Phase Offset In Degrees (0..360)", 0.f);
constexpr OpVertex kGlide0 = float_vertex(
    "Glide", "The amount of glide to use when changing frequencies. 0.0 = no glide, 1.0 = lots of glide.", 0.f);

constexpr OpVertex kSineInputs[] = {
    kEnabled0, kBiPolar0, kFrequency0, kModulation0, kSync0, kPhaseOffset0, kGlide0,
    enum_vertex("Type", "Type of the Sinewave Generator", "ages.enum.sine_type", kWavetable,
                AGES_AG_VERTEX_CONSTRUCTOR),
};
constexpr OpVertex kSawInputs[] = {
    kEnabled0, kBiPolar0, kFrequency0, kModulation0, kSync0, kPhaseOffset0, kGlide0,
    enum_vertex("Type", "Type of the Saw Generator", "ages.enum.saw_type", kPolySmooth, AGES_AG_VERTEX_CONSTRUCTOR),
};
constexpr OpVertex kSquareInputs[] = {
    kEnabled0, kBiPolar0, kFrequency0, kModulation0, kSync0, kPhaseOffset0, kGlide0,
    enum_vertex("Type", "The generator type to make the squarewave", "ages.enum.square_type", kPolySmooth,
                AGES_AG_VERTEX_CONSTRUCTOR),
    float_vertex("Pulse Width", "The Width of the square part of the wave", 0.5f),
};
constexpr OpVertex kTriangleInputs[] = {
    kEnabled0, kBiPolar0, kFrequency0, kModulation0, kSync0, kPhaseOffset0, kGlide0,
    enum_vertex("Type", "The generator type to make the triangle wave", "ages.enum.triangle_type", kPolySmooth,
                AGES_AG_VERTEX_CONSTRUCTOR),
};
// Square's Pulse Width follows Type, one past it.
static_assert(kPulseWidth == kType + 1, "square inputs");
constexpr OpVertex kOscOutputs[] = {audio_vertex("Audio", "The output audio")};

constexpr OpVertex kLfoInputs[] = {
    float_vertex("Frequency", "Frequency of LFO (Hz), clamped at blockrate", 5.f),
    enum_vertex("Shape", "Waveshape of the LFO", "ages.enum.lfo_shape", kShapeSine),
    float_vertex("Min Value", "The minimum output value.", -1.0f),
    float_vertex("Max Value", "The maximum output value.", 1.0f),
    trigger_vertex("Sync", "Phase Reset (block rate only)"),
    float_vertex("Phase Offset", "Phase Offset In Degrees (0..360)", 0.f),
    float_vertex("Pulse Width", "Pulse Width (0..1)", 0.5f),
};
constexpr OpVertex kLfoOutputs[] = {vertex("Out", "Output of the LFO (blockrate)", AGES_AG_TYPE_FLOAT)};

constexpr EnumEntryDesc kSineTypes[] = {
    {kRotation, 0, "Rotation", "2D Rotation"},
    {kSinf, 0, "Sinf", "Pure Math"},
    {kBhaskara, 0, "Bhaskara", "Bhaskara"},
    {kWavetable, 0, "Wavetable", "Wavetable"},
};
constexpr EnumEntryDesc kSawTypes[] = {{kPolySmooth, 0, "PolySmooth", "Poly Smooth"}, {kTrivial, 0, "Trivial", "Trivial"}};
constexpr EnumEntryDesc kLfoShapes[] = {
    {kShapeSine, 0, "Sine", "Sine"},
    {kShapeSaw, 0, "Saw", "Saw"},
    {kShapeTriangle, 0, "Triangle", "Triangle"},
    {kShapeSquare, 0, "Square", "Square"},
};

} // namespace

const EnumDesc g_osc_enums[5] = {
    {"ages.enum.sine_type", kSineTypes, count_of(kSineTypes), 0},
    {"ages.enum.saw_type", kSawTypes, count_of(kSawTypes), 0},
    {"ages.enum.square_type", kSawTypes, count_of(kSawTypes), 0},
    {"ages.enum.triangle_type", kSawTypes, count_of(kSawTypes), 0},
    {"ages.enum.lfo_shape", kLfoShapes, count_of(kLfoShapes), 0},
};

const OpDesc g_osc_ops[5] = {
    {"ages.osc.sine.audio", "ages.osc.sine", "audio", "Sine", "Generators", "Emits an audio signal of a sinusoid.",
     1, 0, 1, 16, kSineInputs, count_of(kSineInputs), count_of(kOscOutputs), kOscOutputs,
     osc_state_size, osc_init, osc_execute<Wave::Sine>, osc_reset, nullptr, nullptr},
    {"ages.osc.saw.audio", "ages.osc.saw", "audio", "Saw", "Generators", "Emits a Saw wave",
     1, 0, 1, 16, kSawInputs, count_of(kSawInputs), count_of(kOscOutputs), kOscOutputs,
     osc_state_size, osc_init, osc_execute<Wave::Saw>, osc_reset, nullptr, nullptr},
    {"ages.osc.square.audio", "ages.osc.square", "audio", "Square", "Generators", "Emits a Square wave",
     1, 0, 1, 16, kSquareInputs, count_of(kSquareInputs), count_of(kOscOutputs), kOscOutputs,
     osc_state_size, osc_init, osc_execute<Wave::Square>, osc_reset, nullptr, nullptr},
    {"ages.osc.triangle.audio", "ages.osc.triangle", "audio", "Triangle", "Generators", "Emits a Triangle wave",
     1, 0, 1, 16, kTriangleInputs, count_of(kTriangleInputs), count_of(kOscOutputs), kOscOutputs,
     osc_state_size, osc_init, osc_execute<Wave::Triangle>, osc_reset, nullptr, nullptr},
    {"ages.osc.lfo", "ages.osc.lfo", "", "LFO", "Generators", "Low frequency oscillator < blockrate",
     1, 0, 1, 16, kLfoInputs, count_of(kLfoInputs), count_of(kLfoOutputs), kLfoOutputs,
     lfo_state_size, lfo_init, lfo_execute, lfo_reset, nullptr, nullptr},
};

} // namespace gen
} // namespace ag
} // namespace ages
