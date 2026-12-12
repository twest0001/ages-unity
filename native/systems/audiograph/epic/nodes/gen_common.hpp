// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes (the operator plumbing its nodes share)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: TDataWriteReference outputs become slot accessors; operators with no
// members become stateless ops. The vertex builders, input accessors and state
// template are shared with the effect ops (fx_common.hpp).
#ifndef AGES_AG_GEN_COMMON_HPP
#define AGES_AG_GEN_COMMON_HPP

#include <stdint.h>

#include "epic/nodes/fx_common.hpp"

namespace ages {
namespace ag {
namespace gen {

using namespace ::ages::ag::fx;

inline float& float_out(const OpContext& ctx, int i) { return *static_cast<float*>(ctx.outputs[i]); }
inline int32_t& int_out(const OpContext& ctx, int i) { return *static_cast<int32_t*>(ctx.outputs[i]); }
inline double& time_out(const OpContext& ctx, int i) { return *static_cast<double*>(ctx.outputs[i]); }
inline Trigger& trigger_out(const OpContext& ctx, int i) { return *static_cast<Trigger*>(ctx.outputs[i]); }
inline uint64_t buffer_in(const void* const* inputs, int i) { return static_cast<const BufferSlot*>(inputs[i])->id; }

// FTrigger::Reset on an output slot. The unused frames are zeroed too, so a reset
// slot holds the bytes of a new one.
inline void clear_trigger(Trigger& t)
{
    const int32_t block_frames = t.block_frames;
    for (int32_t i = 0; i < Trigger::kCapacity; ++i) t.frames[i] = 0;
    t.init(block_frames, false);
}

inline bool input_bound(const OpCreate& create, uint32_t i) { return ((create.bound_inputs >> i) & 1u) != 0; }

// A float to int32 cast that is defined for every input (NaN is zero).
inline int32_t truncate_int32(double v)
{
    if (v >= 2147483647.0) return 2147483647;
    if (v <= -2147483648.0) return (int32_t)(-2147483647 - 1);
    return v == v ? (int32_t)v : 0;
}

// Ops whose outputs are a function of the current inputs: 5.9 computes them
// when the operator is built, on reset and on every block.
template <void (*kCompute)(const OpContext&)>
ages_result computed_init(const OpCreate&, const OpContext& ctx)
{
    kCompute(ctx);
    return AGES_OK;
}

// The seed handling of 5.9's random nodes (EvaluateSeedChanges, then
// RandomStream.Reset). Seed -1 takes the node's seed where 5.9 reads the CPU
// cycle counter.
struct SeededRng {
    uint64_t node_seed;
    Rng rng;
    int32_t seed;
    int32_t is_default;

    // `initialised` is false when the operator is built or reset.
    void evaluate_seed(int32_t input, bool initialised)
    {
        if (input != -1) {
            if (!initialised || is_default || input != seed) {
                seed = input;
                is_default = 0;
            }
        } else if (!initialised || !is_default) {
            seed = -1;
            is_default = 1;
        }
        rng_seed(&rng, is_default ? node_seed : (uint64_t)(uint32_t)seed);
    }
};

// For ops without members.
inline uint64_t no_state_size(const OpCreate&) { return 0; }
inline ages_result no_state_init(const OpCreate&, const OpContext&) { return AGES_OK; }

template <void (*kCompute)(const OpContext&), uint32_t kIn, uint32_t kOut>
constexpr OpDesc computed_op(const char* name, const char* base, const char* variant, const char* display,
                             const char* category, const char* description, const OpVertex (&inputs)[kIn],
                             const OpVertex (&outputs)[kOut])
{
    return {name, base, variant, display, category, description, 1, 0, 1, 16, inputs, kIn, kOut, outputs,
            no_state_size, computed_init<kCompute>, kCompute, kCompute, nullptr, nullptr};
}

} // namespace gen
} // namespace ag
} // namespace ages

#endif
