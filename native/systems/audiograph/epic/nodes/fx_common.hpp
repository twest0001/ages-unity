// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (the operator plumbing its nodes share)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: vertex table builders, slot accessors and one state template take the
// place of the operator classes' plumbing. An effect op's state is one struct S
// with
//     struct Args;                 // what init needs again at reset
//     Args args;
//     void build(Carver&);         // carve the buffers and set every member
// so state_size, init and reset are one code path (reset rebuilds in place).
#ifndef AGES_AG_FX_COMMON_HPP
#define AGES_AG_FX_COMMON_HPP

#include <stdint.h>

#include "ag/trigger.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace fx {

// ages_name_id, usable in constant tables.
constexpr uint32_t name_id(const char* text)
{
    uint32_t h = 2166136261u;
    while (*text) {
        h ^= (uint8_t)*text++;
        h *= 16777619u;
    }
    return h;
}

// ---- vertex tables ---------------------------------------------------------------
constexpr uint64_t float_bits(float v) { return __builtin_bit_cast(uint32_t, v); }
constexpr uint64_t int_bits(int32_t v) { return (uint32_t)v; }
constexpr uint64_t time_bits(double seconds) { return __builtin_bit_cast(uint64_t, seconds); }

constexpr OpVertex vertex(const char* name, const char* description, int32_t type, uint64_t default_bits = 0,
                          uint32_t flags = 0, uint32_t enum_id = 0)
{
    return OpVertex{name, name, description, type, enum_id, flags, 0, default_bits};
}
constexpr OpVertex audio_vertex(const char* name, const char* description)
{
    return vertex(name, description, AGES_AG_TYPE_AUDIO);
}
constexpr OpVertex trigger_vertex(const char* name, const char* description)
{
    return vertex(name, description, AGES_AG_TYPE_TRIGGER);
}
constexpr OpVertex float_vertex(const char* name, const char* description, float v, uint32_t flags = 0)
{
    return vertex(name, description, AGES_AG_TYPE_FLOAT, float_bits(v), flags);
}
constexpr OpVertex int_vertex(const char* name, const char* description, int32_t v, uint32_t flags = 0)
{
    return vertex(name, description, AGES_AG_TYPE_INT32, int_bits(v), flags);
}
constexpr OpVertex bool_vertex(const char* name, const char* description, bool v, uint32_t flags = 0)
{
    return vertex(name, description, AGES_AG_TYPE_BOOL, v ? 1 : 0, flags);
}
constexpr OpVertex time_vertex(const char* name, const char* description, double seconds, uint32_t flags = 0)
{
    return vertex(name, description, AGES_AG_TYPE_TIME, time_bits(seconds), flags);
}
constexpr OpVertex enum_vertex(const char* name, const char* description, const char* enum_name, int32_t v,
                               uint32_t flags = 0)
{
    return vertex(name, description, AGES_AG_TYPE_ENUM, int_bits(v), flags, name_id(enum_name));
}

template <typename T, uint32_t N>
constexpr uint32_t count_of(const T (&)[N])
{
    return N;
}

// ---- slots -----------------------------------------------------------------------
inline const float* audio_in(const void* const* inputs, int i) { return static_cast<const float*>(inputs[i]); }
inline float float_in(const void* const* inputs, int i) { return *static_cast<const float*>(inputs[i]); }
inline int32_t int_in(const void* const* inputs, int i) { return *static_cast<const int32_t*>(inputs[i]); }
inline bool bool_in(const void* const* inputs, int i) { return int_in(inputs, i) != 0; }
inline double time_in(const void* const* inputs, int i) { return *static_cast<const double*>(inputs[i]); }
inline const Trigger& trigger_in(const void* const* inputs, int i) { return *static_cast<const Trigger*>(inputs[i]); }
inline float* audio_out(const OpContext& ctx, int i) { return static_cast<float*>(ctx.outputs[i]); }

inline void zero_audio(float* out, int32_t frames)
{
    for (int32_t i = 0; i < frames; ++i) out[i] = 0.0f;
}
inline void copy_audio(const float* in, float* out, int32_t frames)
{
    for (int32_t i = 0; i < frames; ++i) out[i] = in[i];
}

// ---- state -----------------------------------------------------------------------
template <typename S>
S& state_of(const OpContext& ctx)
{
    return *static_cast<S*>(ctx.state);
}

// Builds S at the front of `block`; returns the bytes it takes. With a null block
// it only measures. Taking the struct first zeroes it, padding included.
template <typename S>
uint64_t build_state(void* block, const typename S::Args& args)
{
    static_assert(alignof(S) <= 16, "state_align is 16");
    Carver carver{static_cast<uint8_t*>(block), 0, ~(uint64_t)0};
    const Rel<S> self = carver.take<S>(1);
    if (block) {
        S& s = *self.get(block);
        s.args = args;
        s.build(carver);
    } else {
        S scratch{};
        scratch.args = args;
        scratch.build(carver);
    }
    return carver.used;
}

// The three state functions of an op whose Args come from the settings and the
// current inputs alone. Reset rebuilds the state and silences the audio outputs.
template <typename S, auto MakeArgs>
uint64_t op_state_size(const OpCreate& create)
{
    return build_state<S>(nullptr, MakeArgs(*create.settings, create.inputs));
}
template <typename S, auto MakeArgs>
ages_result op_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<S>(ctx.state, MakeArgs(*create.settings, create.inputs));
    return AGES_OK;
}
template <typename S, auto MakeArgs, int kAudioOutputs>
void op_reset(const OpContext& ctx)
{
    build_state<S>(ctx.state, MakeArgs(*ctx.settings, ctx.inputs));
    for (int i = 0; i < kAudioOutputs; ++i) zero_audio(audio_out(ctx, i), ctx.settings->block_frames);
}

} // namespace fx
} // namespace ag
} // namespace ages

#endif
