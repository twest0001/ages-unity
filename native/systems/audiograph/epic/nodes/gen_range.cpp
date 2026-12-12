// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundClampNode.cpp,
//           MetasoundMinNode.cpp, MetasoundMaxNode.cpp, MetasoundAbsoluteValueNodes.cpp, MetasoundMapRangeNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become stateless op functions; one table entry per
//    registered type.
//  - Abs of the smallest int32 is itself, and the int32 Map Range cast is
//    defined for NaN and out-of-range results.
//  - Names are ours.
//  Kept from 5.9: the audio Map Range is always clamped, whatever Clamped says.
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

// ---- clamp, min, max ------------------------------------------------------------------------
void clamp_float(const OpContext& ctx)
{
    float_out(ctx, 0) = dsp::clamp_of(float_in(ctx.inputs, 0), float_in(ctx.inputs, 1), float_in(ctx.inputs, 2));
}
void clamp_int(const OpContext& ctx)
{
    int_out(ctx, 0) = dsp::clamp_of(int_in(ctx.inputs, 0), int_in(ctx.inputs, 1), int_in(ctx.inputs, 2));
}
void clamp_audio(const OpContext& ctx)
{
    const float* in = audio_in(ctx.inputs, 0);
    const float* lo = audio_in(ctx.inputs, 1);
    const float* hi = audio_in(ctx.inputs, 2);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) out[i] = dsp::clamp_of(in[i], lo[i], hi[i]);
}

void min_float(const OpContext& ctx) { float_out(ctx, 0) = dsp::min_of(float_in(ctx.inputs, 0), float_in(ctx.inputs, 1)); }
void max_float(const OpContext& ctx) { float_out(ctx, 0) = dsp::max_of(float_in(ctx.inputs, 0), float_in(ctx.inputs, 1)); }
void min_int(const OpContext& ctx) { int_out(ctx, 0) = dsp::min_of(int_in(ctx.inputs, 0), int_in(ctx.inputs, 1)); }
void max_int(const OpContext& ctx) { int_out(ctx, 0) = dsp::max_of(int_in(ctx.inputs, 0), int_in(ctx.inputs, 1)); }
void min_audio(const OpContext& ctx)
{
    const float* a = audio_in(ctx.inputs, 0);
    const float* b = audio_in(ctx.inputs, 1);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) out[i] = dsp::min_of(a[i], b[i]);
}
void max_audio(const OpContext& ctx)
{
    const float* a = audio_in(ctx.inputs, 0);
    const float* b = audio_in(ctx.inputs, 1);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) out[i] = dsp::max_of(a[i], b[i]);
}

// ---- absolute value ----------------------------------------------------------------------
void abs_float(const OpContext& ctx) { float_out(ctx, 0) = dsp::abs_of(float_in(ctx.inputs, 0)); }
void abs_int(const OpContext& ctx)
{
    const int32_t v = int_in(ctx.inputs, 0);
    int_out(ctx, 0) = v < 0 ? (int32_t)(0u - (uint32_t)v) : v;
}
void abs_time(const OpContext& ctx) { time_out(ctx, 0) = __builtin_fabs(time_in(ctx.inputs, 0)); }
void abs_audio(const OpContext& ctx)
{
    const float* in = audio_in(ctx.inputs, 0);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) out[i] = dsp::abs_of(in[i]);
}

// ---- map range ---------------------------------------------------------------------------
enum { kValue, kInA, kInB, kOutA, kOutB, kClamped };

inline float map_value(float value, float in_a, float in_b, float out_a, float out_b, bool clamped)
{
    float pct = dsp::range_pct(in_a, in_b, value);
    if (clamped) pct = dsp::clamp_of(pct, 0.0f, 1.0f);
    return dsp::lerp(out_a, out_b, pct);
}
void map_float(const OpContext& ctx)
{
    float_out(ctx, 0) =
        map_value(float_in(ctx.inputs, kValue), float_in(ctx.inputs, kInA), float_in(ctx.inputs, kInB),
                  float_in(ctx.inputs, kOutA), float_in(ctx.inputs, kOutB), bool_in(ctx.inputs, kClamped));
}
void map_int(const OpContext& ctx)
{
    int_out(ctx, 0) = truncate_int32(map_value(
        (float)int_in(ctx.inputs, kValue), (float)int_in(ctx.inputs, kInA), (float)int_in(ctx.inputs, kInB),
        (float)int_in(ctx.inputs, kOutA), (float)int_in(ctx.inputs, kOutB), bool_in(ctx.inputs, kClamped)));
}
void map_audio(const OpContext& ctx)
{
    const float in_a = float_in(ctx.inputs, kInA);
    const float in_b = float_in(ctx.inputs, kInB);
    const float out_a = float_in(ctx.inputs, kOutA);
    const float out_b = float_in(ctx.inputs, kOutB);
    const float* in = audio_in(ctx.inputs, kValue);
    float* out = audio_out(ctx, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i)
        out[i] = map_value(in[i], in_a, in_b, out_a, out_b, true);
}

// ---- vertex data --------------------------------------------------------------------------
constexpr const char* kClampIn = "Input value to clamp.";
constexpr const char* kClampMin = "The min value to clamp.";
constexpr const char* kClampMax = "The max value to clamp.";
constexpr const char* kClampedText = "The clamped value.";
constexpr OpVertex kClampFloatIn[] = {float_vertex("In", kClampIn, 0.0f), float_vertex("Min", kClampMin, 0.0f),
                                      float_vertex("Max", kClampMax, 0.0f)};
constexpr OpVertex kClampIntIn[] = {int_vertex("In", kClampIn, 0), int_vertex("Min", kClampMin, 0),
                                    int_vertex("Max", kClampMax, 0)};
constexpr OpVertex kClampAudioIn[] = {audio_vertex("In", kClampIn), audio_vertex("Min", kClampMin),
                                      audio_vertex("Max", kClampMax)};
constexpr OpVertex kClampFloatOut[] = {vertex("Value", kClampedText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kClampIntOut[] = {vertex("Value", kClampedText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kClampAudioOut[] = {vertex("Value", kClampedText, AGES_AG_TYPE_AUDIO)};

constexpr const char* kInputA = "Input value A.";
constexpr const char* kInputB = "Input value B.";
constexpr OpVertex kFloatAb[] = {float_vertex("A", kInputA, 0.0f), float_vertex("B", kInputB, 0.0f)};
constexpr OpVertex kIntAb[] = {int_vertex("A", kInputA, 0), int_vertex("B", kInputB, 0)};
constexpr OpVertex kAudioAb[] = {audio_vertex("A", kInputA), audio_vertex("B", kInputB)};
constexpr const char* kMinText = "The min of A and B.";
constexpr const char* kMaxText = "The max of A and B.";
constexpr OpVertex kMinFloatOut[] = {vertex("Value", kMinText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kMinIntOut[] = {vertex("Value", kMinText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kMinAudioOut[] = {vertex("Value", kMinText, AGES_AG_TYPE_AUDIO)};
constexpr OpVertex kMaxFloatOut[] = {vertex("Value", kMaxText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kMaxIntOut[] = {vertex("Value", kMaxText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kMaxAudioOut[] = {vertex("Value", kMaxText, AGES_AG_TYPE_AUDIO)};

constexpr const char* kAbsText = "Input value.";
constexpr const char* kAbsOutText = "The Absolute Value of the input.";
constexpr OpVertex kAbsFloatIn[] = {float_vertex("Input", kAbsText, 0.0f)};
constexpr OpVertex kAbsIntIn[] = {int_vertex("Input", kAbsText, 0)};
constexpr OpVertex kAbsTimeIn[] = {time_vertex("Input", kAbsText, 0.0)};
constexpr OpVertex kAbsAudioIn[] = {audio_vertex("Input", kAbsText)};
constexpr OpVertex kAbsFloatOut[] = {vertex("Value", kAbsOutText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kAbsIntOut[] = {vertex("Value", kAbsOutText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kAbsTimeOut[] = {vertex("Value", kAbsOutText, AGES_AG_TYPE_TIME)};
constexpr OpVertex kAbsAudioOut[] = {vertex("Value", kAbsOutText, AGES_AG_TYPE_AUDIO)};

constexpr const char* kMapIn = "Input value to map.";
constexpr const char* kMapInA = "The min input value range.";
constexpr const char* kMapInB = "The max input value range.";
constexpr const char* kMapOutA = "The min output value range.";
constexpr const char* kMapOutB = "The max output value range.";
constexpr OpVertex kMapClampedIn =
    bool_vertex("Clamped", "Whether or not to clamp the input to the specified input range.", true);
constexpr OpVertex kMapFloatIn[] = {
    float_vertex("In", kMapIn, 0.0f),         float_vertex("In Range A", kMapInA, 0.0f),
    float_vertex("In Range B", kMapInB, 1.0f), float_vertex("Out Range A", kMapOutA, 0.0f),
    float_vertex("Out Range B", kMapOutB, 1.0f), kMapClampedIn};
constexpr OpVertex kMapIntIn[] = {
    int_vertex("In", kMapIn, 0),           int_vertex("In Range A", kMapInA, 0),
    int_vertex("In Range B", kMapInB, 100), int_vertex("Out Range A", kMapOutA, 0),
    int_vertex("Out Range B", kMapOutB, 100), kMapClampedIn};
constexpr OpVertex kMapAudioIn[] = {
    audio_vertex("In", kMapIn),                  float_vertex("In Range A", kMapInA, -1.0f),
    float_vertex("In Range B", kMapInB, 1.0f),   float_vertex("Out Range A", kMapOutA, -1.0f),
    float_vertex("Out Range B", kMapOutB, 1.0f), kMapClampedIn};
constexpr const char* kMapOutText = "Mapped output value.";
constexpr OpVertex kMapFloatOut[] = {vertex("Out Value", kMapOutText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kMapIntOut[] = {vertex("Out Value", kMapOutText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kMapAudioOut[] = {vertex("Out Value", kMapOutText, AGES_AG_TYPE_AUDIO)};

#define AGES_RANGE_OP(compute, op, type, label, text, inputs, outputs)                                     \
    computed_op<compute>("ages.math." op "." type, "ages.math." op, type, label, "Math", text, inputs, outputs)

constexpr const char* kClampDesc = "Returns the clamped value of the input within the given value range.";
constexpr const char* kMinDesc = "Returns the min of A and B.";
constexpr const char* kMaxDesc = "Returns the max of A and B.";
constexpr const char* kAbsDesc = "Returns the Absolute Value of the input.";
constexpr const char* kMapDesc = "Maps an input value in the given input range to the given output range.";

} // namespace

const OpDesc g_range_ops[16] = {
    AGES_RANGE_OP(clamp_float, "clamp", "float", "Clamp (Float)", kClampDesc, kClampFloatIn, kClampFloatOut),
    AGES_RANGE_OP(clamp_int, "clamp", "int32", "Clamp (Int32)", kClampDesc, kClampIntIn, kClampIntOut),
    AGES_RANGE_OP(clamp_audio, "clamp", "audio", "Clamp (Audio)", kClampDesc, kClampAudioIn, kClampAudioOut),
    AGES_RANGE_OP(min_float, "min", "float", "Min (Float)", kMinDesc, kFloatAb, kMinFloatOut),
    AGES_RANGE_OP(min_int, "min", "int32", "Min (Int32)", kMinDesc, kIntAb, kMinIntOut),
    AGES_RANGE_OP(min_audio, "min", "audio", "Min (Audio)", kMinDesc, kAudioAb, kMinAudioOut),
    AGES_RANGE_OP(max_float, "max", "float", "Max (Float)", kMaxDesc, kFloatAb, kMaxFloatOut),
    AGES_RANGE_OP(max_int, "max", "int32", "Max (Int32)", kMaxDesc, kIntAb, kMaxIntOut),
    AGES_RANGE_OP(max_audio, "max", "audio", "Max (Audio)", kMaxDesc, kAudioAb, kMaxAudioOut),
    AGES_RANGE_OP(abs_float, "abs", "float", "Abs (Float)", kAbsDesc, kAbsFloatIn, kAbsFloatOut),
    AGES_RANGE_OP(abs_int, "abs", "int32", "Abs (Int32)", kAbsDesc, kAbsIntIn, kAbsIntOut),
    AGES_RANGE_OP(abs_time, "abs", "time", "Abs (Time)", kAbsDesc, kAbsTimeIn, kAbsTimeOut),
    AGES_RANGE_OP(abs_audio, "abs", "audio", "Abs (Audio)", kAbsDesc, kAbsAudioIn, kAbsAudioOut),
    AGES_RANGE_OP(map_float, "map_range", "float", "Map Range (Float)", kMapDesc, kMapFloatIn, kMapFloatOut),
    AGES_RANGE_OP(map_int, "map_range", "int32", "Map Range (Int32)", kMapDesc, kMapIntIn, kMapIntOut),
    AGES_RANGE_OP(map_audio, "map_range", "audio", "Map Range (Audio)", kMapDesc, kMapAudioIn, kMapAudioOut),
};

} // namespace gen
} // namespace ag
} // namespace ages
