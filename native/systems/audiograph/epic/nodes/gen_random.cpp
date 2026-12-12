// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Public/MetasoundRandomNode.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - The engine's random stream is not ported: draws come from ages::ag::Rng, so
//    the sequences differ from 5.9's.
//  - Where 5.9 seeds from the CPU cycle counter (Seed -1), the seed comes from the
//    node's seed (instance seed and node uid), so a run repeats.
//  - Vertex data in constant tables; names are ours.
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

enum { kNext, kResetIn, kSeed, kMin, kMax };
enum { kOnNext, kOnReset, kValue };
constexpr int32_t kDefaultSeed = -1;


// ---- one draw into the value output ------------------------------------------------------
struct FloatValue {
    static void draw(const OpContext& ctx, const void* const* inputs, Rng& rng)
    {
        const float lo = float_in(inputs, kMin);
        const float hi = float_in(inputs, kMax);
        float_out(ctx, kValue) = lo + (hi - lo) * rng_unit(&rng);
    }
};
struct IntValue {
    static int32_t range(Rng& rng, int32_t lo, int32_t hi)
    {
        const float unit = rng_unit(&rng);
        const int64_t span = (int64_t)hi - (int64_t)lo + 1;
        if (span <= 0) return lo;
        int64_t offset = (int64_t)(unit * (float)span);
        if (offset > span - 1) offset = span - 1;
        return (int32_t)((int64_t)lo + offset);
    }
    static void draw(const OpContext& ctx, const void* const* inputs, Rng& rng)
    {
        int_out(ctx, kValue) = range(rng, int_in(inputs, kMin), int_in(inputs, kMax));
    }
};
struct BoolValue {
    static void draw(const OpContext& ctx, const void* const*, Rng& rng)
    {
        int_out(ctx, kValue) = IntValue::range(rng, 0, 1);
    }
};
struct TimeValue {
    static void draw(const OpContext& ctx, const void* const* inputs, Rng& rng)
    {
        const float lo = (float)time_in(inputs, kMin);
        const float hi = (float)time_in(inputs, kMax);
        time_out(ctx, kValue) = (double)(lo + (hi - lo) * rng_unit(&rng));
    }
};

uint64_t random_state_size(const OpCreate&) { return sizeof(SeededRng); }

template <typename V>
void restart_node(SeededRng& s, const OpContext& ctx, const void* const* inputs)
{
    clear_trigger(trigger_out(ctx, kOnNext));
    clear_trigger(trigger_out(ctx, kOnReset));
    s.evaluate_seed(int_in(inputs, kSeed), false);
    V::draw(ctx, inputs, s.rng); // the value has to start as something
}

template <typename V>
ages_result random_init(const OpCreate& create, const OpContext& ctx)
{
    SeededRng& s = state_of<SeededRng>(ctx);
    s.node_seed = create.seed; // already differs per node uid
    restart_node<V>(s, ctx, create.inputs);
    return AGES_OK;
}

template <typename V>
void random_execute(const OpContext& ctx)
{
    SeededRng& s = state_of<SeededRng>(ctx);
    trigger_out(ctx, kOnReset).advance_block();
    trigger_out(ctx, kOnNext).advance_block();
    const auto ignore = [](int32_t, int32_t) {};
    trigger_in(ctx.inputs, kResetIn).execute_block(ignore, [&](int32_t start, int32_t) {
        s.evaluate_seed(int_in(ctx.inputs, kSeed), true);
        V::draw(ctx, ctx.inputs, s.rng);
        trigger_out(ctx, kOnReset).trigger_frame(start);
    });
    trigger_in(ctx.inputs, kNext).execute_block(ignore, [&](int32_t start, int32_t) {
        V::draw(ctx, ctx.inputs, s.rng);
        trigger_out(ctx, kOnNext).trigger_frame(start);
    });
}

template <typename V>
void random_reset(const OpContext& ctx)
{
    restart_node<V>(state_of<SeededRng>(ctx), ctx, ctx.inputs);
}

// ---- vertex data -------------------------------------------------------------------------
constexpr OpVertex kNextIn = trigger_vertex("Next", "Trigger to generate the next random integer.");
constexpr OpVertex kResetTriggerIn = trigger_vertex(
    "Reset", "Trigger to reset the random sequence with the supplied seed. Useful to get randomized repetition.");
constexpr OpVertex kSeedIn = int_vertex(
    "Seed", "The seed value to use for the random node. Set to -1 to use a random seed.", kDefaultSeed);
constexpr const char* kMinText = "Min random value.";
constexpr const char* kMaxText = "Max random value.";

constexpr OpVertex kFloatInputs[] = {
    kNextIn, kResetTriggerIn, kSeedIn, float_vertex("Min", kMinText, 0.0f), float_vertex("Max", kMaxText, 1.0f),
};
constexpr OpVertex kIntInputs[] = {
    kNextIn, kResetTriggerIn, kSeedIn, int_vertex("Min", kMinText, 0), int_vertex("Max", kMaxText, 100),
};
constexpr OpVertex kBoolInputs[] = {kNextIn, kResetTriggerIn, kSeedIn};
constexpr OpVertex kTimeInputs[] = {
    kNextIn, kResetTriggerIn, kSeedIn, time_vertex("Min", kMinText, 0.0), time_vertex("Max", kMaxText, 1.0),
};

constexpr OpVertex kOnNextOut = trigger_vertex("On Next", "Triggers when next is triggered.");
constexpr OpVertex kOnResetOut = trigger_vertex("On Reset", "Triggers when reset is triggered.");
constexpr const char* kValueText = "The randomly generated value.";
constexpr OpVertex kFloatOutputs[] = {kOnNextOut, kOnResetOut, vertex("Value", kValueText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kIntOutputs[] = {kOnNextOut, kOnResetOut, vertex("Value", kValueText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kBoolOutputs[] = {kOnNextOut, kOnResetOut, vertex("Value", kValueText, AGES_AG_TYPE_BOOL)};
constexpr OpVertex kTimeOutputs[] = {kOnNextOut, kOnResetOut, vertex("Value", kValueText, AGES_AG_TYPE_TIME)};

template <typename V, uint32_t kIn>
constexpr OpDesc random_op(const char* name, const char* variant, const char* display, const OpVertex (&inputs)[kIn],
                           const OpVertex (&outputs)[3])
{
    return {name, "ages.random.get", variant, display, "Random", "Generates a random value.",
            1, 0, 1, 16, inputs, kIn, 3, outputs,
            random_state_size, random_init<V>, random_execute<V>, random_reset<V>, nullptr, nullptr};
}

} // namespace

const OpDesc g_random_ops[4] = {
    random_op<FloatValue>("ages.random.get.float", "float", "Random (Float)", kFloatInputs, kFloatOutputs),
    random_op<IntValue>("ages.random.get.int32", "int32", "Random (Int)", kIntInputs, kIntOutputs),
    random_op<BoolValue>("ages.random.get.bool", "bool", "Random (Bool)", kBoolInputs, kBoolOutputs),
    random_op<TimeValue>("ages.random.get.time", "time", "Random (Time)", kTimeInputs, kTimeOutputs),
};

} // namespace gen
} // namespace ag
} // namespace ages
