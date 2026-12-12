// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundMathNodes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - One constant op table entry per registered (operator, data type) pair; each
//    has one primary and one additional operand, as the registered nodes do.
//  - Int32 add, subtract and multiply wrap; INT32_MIN / -1 gives INT32_MIN and
//    INT32_MIN % -1 gives 0 (5.9 leaves both to the platform).
//  - Power and log use amath.
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/array_math.hpp"
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

enum class Math { Add, Sub, Mul, Div, Mod, Pow, Log };
enum { kPrimary, kOperand };

// ---- one block (or value) of each operator ---------------------------------------
template <Math kMath>
void compute_float(const OpContext& ctx)
{
    const float a = float_in(ctx.inputs, kPrimary);
    const float b = float_in(ctx.inputs, kOperand);
    float result = a;
    if constexpr (kMath == Math::Add) result = a + b;
    else if constexpr (kMath == Math::Sub) result = a - b;
    else if constexpr (kMath == Math::Mul) result = a * b;
    else if constexpr (kMath == Math::Div) { if (b != 0.0f) result = a / b; }
    else if constexpr (kMath == Math::Pow) result = amath::pow(a, b);
    else result = amath::log(dsp::max_of(dsp::kSmallNumber, b)) / amath::log(dsp::max_of(dsp::kSmallNumber, a));
    float_out(ctx, 0) = result;
}

template <Math kMath>
void compute_int(const OpContext& ctx)
{
    const int32_t a = int_in(ctx.inputs, kPrimary);
    const int32_t b = int_in(ctx.inputs, kOperand);
    int32_t result = a;
    if constexpr (kMath == Math::Add) result = (int32_t)((uint32_t)a + (uint32_t)b);
    else if constexpr (kMath == Math::Sub) result = (int32_t)((uint32_t)a - (uint32_t)b);
    else if constexpr (kMath == Math::Mul) result = (int32_t)((uint32_t)a * (uint32_t)b);
    else if constexpr (kMath == Math::Div) {
        if (b == -1) result = (int32_t)(0u - (uint32_t)a);
        else if (b != 0) result = a / b;
    } else {
        if (b == -1) result = 0;
        else if (b != 0) result = a % b;
    }
    int_out(ctx, 0) = result;
}

template <Math kMath>
void compute_time(const OpContext& ctx)
{
    const double a = time_in(ctx.inputs, kPrimary);
    const double b = time_in(ctx.inputs, kOperand);
    time_out(ctx, 0) = kMath == Math::Add ? a + b : a - b;
}

template <Math kMath>
void compute_time_float(const OpContext& ctx)
{
    const double a = time_in(ctx.inputs, kPrimary);
    const float b = float_in(ctx.inputs, kOperand);
    double result = a;
    if constexpr (kMath == Math::Mul) result = a * (double)b;
    else { if (b != 0.0f) result = a / (double)b; }
    time_out(ctx, 0) = result;
}

template <Math kMath>
void compute_audio(const OpContext& ctx)
{
    const float* a = audio_in(ctx.inputs, kPrimary);
    const float* b = audio_in(ctx.inputs, kOperand);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) {
        if constexpr (kMath == Math::Add) out[i] = a[i] + b[i];
        else if constexpr (kMath == Math::Sub) out[i] = a[i] - b[i];
        else out[i] = a[i] * b[i];
    }
}

void compute_add_audio_float(const OpContext& ctx)
{
    float* out = audio_out(ctx, 0);
    copy_audio(audio_in(ctx.inputs, kPrimary), out, ctx.settings->block_frames);
    dsp::array_add_constant_in_place(out, ctx.settings->block_frames, float_in(ctx.inputs, kOperand));
}

// Stateless operators compute when they are built, on every block and on reset.
template <void (*kCompute)(const OpContext&)>
ages_result math_init(const OpCreate&, const OpContext& ctx)
{
    kCompute(ctx);
    return AGES_OK;
}

// ---- audio multiplied by a float -----------------------------------------------------
// The gain ramps over the block when it changes.
struct GainState {
    int32_t initialised;
    float last_gain;
};

uint64_t gain_state_size(const OpCreate&) { return sizeof(GainState); }

ages_result gain_init(const OpCreate&, const OpContext& ctx)
{
    GainState& s = state_of<GainState>(ctx);
    s.initialised = 0;
    s.last_gain = 0.0f;
    zero_audio(audio_out(ctx, 0), ctx.settings->block_frames);
    return AGES_OK;
}

void gain_execute(const OpContext& ctx)
{
    GainState& s = state_of<GainState>(ctx);
    constexpr float kMaxGain = 3.402823466e+38f / 1024.f;
    const float gain = dsp::clamp_of(float_in(ctx.inputs, kOperand), -kMaxGain, kMaxGain);
    if (!s.initialised) {
        s.initialised = 1;
        s.last_gain = gain;
    }
    float* out = audio_out(ctx, 0);
    copy_audio(audio_in(ctx.inputs, kPrimary), out, ctx.settings->block_frames);
    dsp::array_fade(out, ctx.settings->block_frames, s.last_gain, gain);
    s.last_gain = gain;
}

void gain_reset(const OpContext& ctx) { gain_init(OpCreate{}, ctx); }

// ---- vertex data -----------------------------------------------------------------------
constexpr const char* kA = "PrimaryOperand";
constexpr const char* kB = "AdditionalOperands";

struct Inputs {
    OpVertex v[2];
};
constexpr Inputs floats(const char* a, const char* b, float d)
{
    return {{float_vertex(kA, a, d), float_vertex(kB, b, d)}};
}
constexpr Inputs ints(const char* a, const char* b, int32_t d)
{
    return {{int_vertex(kA, a, d), int_vertex(kB, b, d)}};
}
constexpr Inputs times(const char* a, const char* b) { return {{time_vertex(kA, a, 0.0), time_vertex(kB, b, 0.0)}}; }
constexpr Inputs time_by_float(const char* a, const char* b)
{
    return {{time_vertex(kA, a, 1.0), float_vertex(kB, b, 1.0f)}};
}
constexpr Inputs audios(const char* a, const char* b) { return {{audio_vertex(kA, a), audio_vertex(kB, b)}}; }
constexpr Inputs audio_by_float(const char* a, const char* b, float d)
{
    return {{audio_vertex(kA, a), float_vertex(kB, b, d)}};
}

constexpr Inputs kAddFloatIn = floats("Initial addend.", "Additional addend(s).", 0.f);
constexpr Inputs kAddIntIn = ints("Initial addend.", "Additional addend(s).", 0);
constexpr Inputs kAddAudioIn = audios("First addend.", "Additional addends.");
constexpr Inputs kAddTimeIn = times("First addend.", "Additional addends.");
constexpr Inputs kAddAudioFloatIn = audio_by_float("Audio Buffer to add offset(s) to.",
                                                   "Float addends of which to offset buffer samples.", 0.f);
constexpr Inputs kSubFloatIn = floats("Minuend.", "Subtrahend(s).", 0.f);
constexpr Inputs kSubIntIn = ints("Minuend.", "Subtrahend(s).", 0);
constexpr Inputs kSubAudioIn =
    audios("Initial buffer to act as minuend.", "Additional buffers to act as subtrahend(s).");
constexpr Inputs kSubTimeIn = times("Time minuend.", "Time subtrahends.");
constexpr Inputs kMulFloatIn = floats("Initial multiplicand.", "Additional multiplicand(s).", 1.f);
constexpr Inputs kMulIntIn = ints("Initial multiplicand.", "Additional multiplicand(s).", 1);
constexpr Inputs kMulAudioIn = audios("Initial audio to multiply.", "Additional audio to multiply sample-by-sample.");
constexpr Inputs kMulAudioFloatIn = audio_by_float(
    "Audio multiplicand.",
    "Float multiplicand to apply sample-by-sample to audio. Interpolates over buffer size on value change.", 1.f);
constexpr Inputs kMulTimeIn = time_by_float("Time multiplicand.", "Float multiplicand(s).");
constexpr Inputs kDivFloatIn = floats("Dividend.", "Divisor(s).", 1.f);
constexpr Inputs kDivIntIn = ints("Dividend.", "Divisor(s).", 1);
constexpr Inputs kDivTimeIn = time_by_float("Time dividend.", "Float divisor(s).");
constexpr Inputs kModIntIn = ints("Dividend.", "Divisor(s).", 1);
constexpr Inputs kPowIn = floats("The base of the power", "The exponent to take the base to the power of", 0.f);
constexpr Inputs kLogIn = floats("The base of the logarithm", "The value to find the logarithm of", 0.f);

constexpr OpVertex out_vertex(const char* description, int32_t type) { return vertex("Out", description, type); }
constexpr OpVertex kAddFloatOut = out_vertex("Math operation result", AGES_AG_TYPE_FLOAT);
constexpr OpVertex kAddIntOut = out_vertex("Math operation result", AGES_AG_TYPE_INT32);
constexpr OpVertex kAddTimeOut = out_vertex("Math operation result", AGES_AG_TYPE_TIME);
constexpr OpVertex kAudioOut = out_vertex("Resulting buffer.", AGES_AG_TYPE_AUDIO);
constexpr OpVertex kSubFloatOut = out_vertex("Subtraction result", AGES_AG_TYPE_FLOAT);
constexpr OpVertex kSubIntOut = out_vertex("Subtraction result", AGES_AG_TYPE_INT32);
constexpr OpVertex kSubTimeOut = out_vertex("Resulting time value", AGES_AG_TYPE_TIME);
constexpr OpVertex kMulFloatOut = out_vertex("Multiplication result", AGES_AG_TYPE_FLOAT);
constexpr OpVertex kMulIntOut = out_vertex("Multiplication result", AGES_AG_TYPE_INT32);
constexpr OpVertex kMulTimeOut = out_vertex("Time float multiplication output", AGES_AG_TYPE_TIME);
constexpr OpVertex kDivFloatOut = out_vertex("Division result", AGES_AG_TYPE_FLOAT);
constexpr OpVertex kDivIntOut = out_vertex("Division result", AGES_AG_TYPE_INT32);
constexpr OpVertex kDivTimeOut = out_vertex("Time divide-by-float output", AGES_AG_TYPE_TIME);
constexpr OpVertex kModIntOut = out_vertex("Modulo result", AGES_AG_TYPE_INT32);
constexpr OpVertex kPowOut = out_vertex("Returns Base to the Exponent power", AGES_AG_TYPE_FLOAT);
constexpr OpVertex kLogOut = out_vertex("The logarithm of the inputted value", AGES_AG_TYPE_FLOAT);

template <void (*kCompute)(const OpContext&)>
constexpr OpDesc math_op(const char* name, const char* base, const char* variant, const char* display,
                         const char* description, const Inputs& inputs, const OpVertex& output)
{
    return {name, base, variant, display, "Math", description,
            1, 0, 1, 16, inputs.v, 2, 1, &output,
            no_state_size, math_init<kCompute>, kCompute, kCompute, nullptr, nullptr};
}

} // namespace

const OpDesc g_math_ops[20] = {
    math_op<compute_float<Math::Add>>("ages.math.add.float", "ages.math.add", "float", "Add (Float)",
                                      "Adds floats.", kAddFloatIn, kAddFloatOut),
    math_op<compute_int<Math::Add>>("ages.math.add.int32", "ages.math.add", "int32", "Add (Int32)",
                                    "Adds int32s.", kAddIntIn, kAddIntOut),
    math_op<compute_audio<Math::Add>>("ages.math.add.audio", "ages.math.add", "audio", "Add (Audio)",
                                      "Adds buffers together by sample.", kAddAudioIn, kAudioOut),
    math_op<compute_time<Math::Add>>("ages.math.add.time", "ages.math.add", "time", "Add (Time)",
                                     "Adds time values.", kAddTimeIn, kAddTimeOut),
    math_op<compute_add_audio_float>("ages.math.add.audio_float", "ages.math.add", "audio_float",
                                     "Add (Float to Audio)", "Add floats to buffer sample-by-sample.",
                                     kAddAudioFloatIn, kAudioOut),
    math_op<compute_float<Math::Sub>>("ages.math.sub.float", "ages.math.sub", "float", "Subtract (Float)",
                                      "Subtracts floats.", kSubFloatIn, kSubFloatOut),
    math_op<compute_int<Math::Sub>>("ages.math.sub.int32", "ages.math.sub", "int32", "Subtract (Int32)",
                                    "Subtracts int32s.", kSubIntIn, kSubIntOut),
    math_op<compute_audio<Math::Sub>>("ages.math.sub.audio", "ages.math.sub", "audio", "Subtract (Audio)",
                                      "Subtracts buffers sample-by-sample.", kSubAudioIn, kAudioOut),
    math_op<compute_time<Math::Sub>>("ages.math.sub.time", "ages.math.sub", "time", "Subtract (Time)",
                                     "Subtracts time values.", kSubTimeIn, kSubTimeOut),
    math_op<compute_float<Math::Mul>>("ages.math.mul.float", "ages.math.mul", "float", "Multiply (Float)",
                                      "Multiplies floats.", kMulFloatIn, kMulFloatOut),
    math_op<compute_int<Math::Mul>>("ages.math.mul.int32", "ages.math.mul", "int32", "Multiply (Int32)",
                                    "Multiplies int32s.", kMulIntIn, kMulIntOut),
    math_op<compute_audio<Math::Mul>>("ages.math.mul.audio", "ages.math.mul", "audio", "Multiply (Audio)",
                                      "Multiplies buffers together sample-by-sample.", kMulAudioIn, kAudioOut),
    {"ages.math.mul.audio_float", "ages.math.mul", "audio_float", "Multiply (Audio by Float)", "Math",
     "Multiplies buffer by float scalars.", 1, 0, 1, 16, kMulAudioFloatIn.v, 2, 1, &kAudioOut,
     gain_state_size, gain_init, gain_execute, gain_reset, nullptr, nullptr},
    math_op<compute_time_float<Math::Mul>>("ages.math.mul.time_float", "ages.math.mul", "time_float",
                                           "Multiply (Time by Float)", "Scales time by floats.", kMulTimeIn,
                                           kMulTimeOut),
    math_op<compute_float<Math::Div>>("ages.math.div.float", "ages.math.div", "float", "Divide (Float)",
                                      "Divide float by another float.", kDivFloatIn, kDivFloatOut),
    math_op<compute_int<Math::Div>>("ages.math.div.int32", "ages.math.div", "int32", "Divide (Int32)",
                                    "Divide int32 by another int32.", kDivIntIn, kDivIntOut),
    math_op<compute_time_float<Math::Div>>("ages.math.div.time_float", "ages.math.div", "time_float",
                                           "Divide (Time by Float)", "Divides time by floats.", kDivTimeIn,
                                           kDivTimeOut),
    math_op<compute_int<Math::Mod>>("ages.math.mod.int32", "ages.math.mod", "int32", "Modulo (Int32)",
                                    "Modulo int32 by another int32.", kModIntIn, kModIntOut),
    math_op<compute_float<Math::Pow>>("ages.math.pow.float", "ages.math.pow", "float", "Power (Float)",
                                      "Raise float to the power of another float.", kPowIn, kPowOut),
    math_op<compute_float<Math::Log>>("ages.math.log.float", "ages.math.log", "float", "Log (Float)",
                                      "Calculate float-base logarithm of another float.", kLogIn, kLogOut),
};

} // namespace gen
} // namespace ag
} // namespace ages
