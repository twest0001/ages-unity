// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundFrontend/Public/MetasoundArrayNodes.h,
//           MetasoundArrayRandomNode.h, MetasoundArrayShuffleNode.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundFrontend/Private/MetasoundArrayNodes.cpp,
//           MetasoundArrayRandomNode.cpp, MetasoundArrayShuffleNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator class templates become op functions on 4 or 8 byte elements, for
//    float, int32, bool, time and buffer arrays (5.9 also makes String arrays,
//    which a slot cannot hold here).
//  - Array values have a fixed capacity: Concatenate drops what does not fit.
//  - Random Get and Shuffle have no state shared between nodes, so the Enable
//    Shared State inputs are not there.
//  - Random Get and Shuffle draw from ages::ag::Rng, seeded per node when Seed
//    is -1. Resetting the node also resets Random Get's history and stream.
//  - Names are ours.
//  Kept from 5.9: Set copies its input array only when built and on reset.
#include <string.h>

#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

inline const ArrayHeader& array_in(const void* const* inputs, int i)
{
    return *static_cast<const ArrayHeader*>(inputs[i]);
}
inline ArrayHeader& array_out(const OpContext& ctx, int i) { return *static_cast<ArrayHeader*>(ctx.outputs[i]); }

// Elements past the count stay zero, so a reset slot holds the bytes of a new one.
template <typename T>
void set_count(ArrayHeader& out, uint32_t count)
{
    for (uint32_t i = count; i < out.count; ++i) out.data<T>()[i] = 0;
    out.count = count;
}

template <typename T>
uint32_t append(ArrayHeader& out, uint32_t at, const T* from, uint32_t count)
{
    const uint32_t room = out.capacity - at;
    const uint32_t n = count < room ? count : room;
    if (n) memcpy(out.data<T>() + at, from, (size_t)n * sizeof(T));
    return at + n;
}

template <typename T> T& element_out(const OpContext& ctx, int i) { return *static_cast<T*>(ctx.outputs[i]); }

inline bool triggered(const OpContext& ctx, int i) { return trigger_in(ctx.inputs, i).num_triggered_in_block() > 0; }

// ---- num and last index ----------------------------------------------------------------------
void num_compute(const OpContext& ctx) { int_out(ctx, 0) = (int32_t)array_in(ctx.inputs, 0).count; }
void last_index_compute(const OpContext& ctx) { int_out(ctx, 0) = (int32_t)array_in(ctx.inputs, 0).count - 1; }

// ---- get -------------------------------------------------------------------------------------
enum { kGetTrigger, kGetArray, kGetIndex };

template <typename T>
void get_copy(const OpContext& ctx)
{
    const ArrayHeader& array = array_in(ctx.inputs, kGetArray);
    const int32_t index = int_in(ctx.inputs, kGetIndex);
    if (index >= 0 && (uint32_t)index < array.count) element_out<T>(ctx, 0) = array.data<T>()[index];
}
template <typename T>
void get_reset(const OpContext& ctx)
{
    element_out<T>(ctx, 0) = 0;
    get_copy<T>(ctx);
}
template <typename T>
ages_result get_init(const OpCreate&, const OpContext& ctx)
{
    get_reset<T>(ctx);
    return AGES_OK;
}
template <typename T>
void get_execute(const OpContext& ctx)
{
    if (triggered(ctx, kGetTrigger)) get_copy<T>(ctx);
}

// ---- set -------------------------------------------------------------------------------------
enum { kSetTrigger, kSetArray, kSetIndex, kSetValue };

template <typename T>
void set_reset(const OpContext& ctx)
{
    const ArrayHeader& from = array_in(ctx.inputs, kSetArray);
    ArrayHeader& out = array_out(ctx, 0);
    set_count<T>(out, append<T>(out, 0, from.data<T>(), from.count));
}
template <typename T>
ages_result set_init(const OpCreate&, const OpContext& ctx)
{
    set_reset<T>(ctx);
    return AGES_OK;
}
template <typename T>
void set_execute(const OpContext& ctx)
{
    if (!triggered(ctx, kSetTrigger)) return;
    ArrayHeader& out = array_out(ctx, 0);
    const int32_t index = int_in(ctx.inputs, kSetIndex);
    if (index >= 0 && (uint32_t)index < out.count)
        out.data<T>()[index] = *static_cast<const T*>(ctx.inputs[kSetValue]);
}

// ---- concatenate and subset ------------------------------------------------------------------
ages_result empty_init(const OpCreate&, const OpContext&) { return AGES_OK; }
template <typename T> void empty_reset(const OpContext& ctx) { set_count<T>(array_out(ctx, 0), 0); }

template <typename T>
void concat_execute(const OpContext& ctx)
{
    if (!triggered(ctx, 0)) return;
    const ArrayHeader& left = array_in(ctx.inputs, 1);
    const ArrayHeader& right = array_in(ctx.inputs, 2);
    ArrayHeader& out = array_out(ctx, 0);
    uint32_t count = append<T>(out, 0, left.data<T>(), left.count);
    count = append<T>(out, count, right.data<T>(), right.count);
    set_count<T>(out, count);
}

template <typename T>
void subset_execute(const OpContext& ctx)
{
    if (!triggered(ctx, 0)) return;
    const ArrayHeader& in = array_in(ctx.inputs, 1);
    ArrayHeader& out = array_out(ctx, 0);
    const int32_t start = int_in(ctx.inputs, 2) > 0 ? int_in(ctx.inputs, 2) : 0;
    const int64_t past_end = (int64_t)int_in(ctx.inputs, 3) + 1;
    const int64_t end = past_end < (int64_t)in.count ? past_end : (int64_t)in.count;
    uint32_t count = 0;
    if (start < end) count = append<T>(out, 0, in.data<T>() + start, (uint32_t)(end - start));
    set_count<T>(out, count);
}

// The slot capacity of an array input, which bounds the state sized from it.
inline uint32_t capacity_of(const OpCreate& create, int i) { return array_in(create.inputs, i).capacity; }

inline uint64_t stream_seed(uint64_t node_seed, int32_t seed)
{
    return seed == -1 ? node_seed : (uint64_t)(uint32_t)seed;
}

// ---- random get ------------------------------------------------------------------------------
enum { kNext, kResetIn, kInArray, kWeights, kSeed, kNoRepeats };
enum { kOnNext, kOnReset, kValue, kIndex };

struct RandomGetState {
    struct Args {
        uint64_t node_seed;
        uint32_t capacity;
        uint32_t _pad0;
    };
    Args args;
    Rng rng;
    int32_t seed;
    int32_t initialised;
    int32_t max_index;
    int32_t no_repeat;
    uint32_t head; // oldest entry of the history ring
    uint32_t held;
    Rel<int32_t> history; // the last `held` indices chosen
    Rel<uint32_t> used;   // bit per index: it is in the history

    void build(Carver& carver)
    {
        history = carver.take<int32_t>(args.capacity / 2 + 1);
        used = carver.take<uint32_t>(args.capacity / 32 + 1);
        rng = Rng{};
        seed = -1;
        initialised = 0;
        max_index = 0;
        no_repeat = -1;
        head = 0;
        held = 0;
    }

    bool is_used(uint32_t i) { return (used.get(this)[i / 32] >> (i % 32)) & 1u; }
    void mark(uint32_t i, bool on)
    {
        if (on) used.get(this)[i / 32] |= 1u << (i % 32);
        else used.get(this)[i / 32] &= ~(1u << (i % 32));
    }
    void forget()
    {
        for (uint32_t i = 0; i < history.count; ++i) history.get(this)[i] = 0;
        for (uint32_t i = 0; i < used.count; ++i) used.get(this)[i] = 0;
        head = 0;
        held = 0;
    }
    // FArrayRandomGet::UpdateState.
    void update(int32_t new_seed, uint32_t count, int32_t no_repeats)
    {
        if (!initialised || new_seed != seed) {
            seed = new_seed;
            rng_seed(&rng, stream_seed(args.node_seed, seed));
            initialised = 1;
        }
        max_index = (int32_t)(count < args.capacity ? count : args.capacity);
        int32_t order = 0;
        if (max_index > 2) {
            const int32_t half = max_index / 2;
            order = no_repeats == -1 ? half : (no_repeats < 0 ? 0 : (no_repeats > half ? half : no_repeats));
        }
        if (order != no_repeat) {
            forget();
            no_repeat = order;
        }
    }
    float total_weight(const float* weights, uint32_t weight_count)
    {
        float total = 0.0f;
        for (int32_t i = 0; i < max_index; ++i)
            if (!is_used((uint32_t)i)) total += weights[(uint32_t)i % weight_count];
        return total;
    }
    int32_t next_value(const float* weights, uint32_t weight_count)
    {
        float total = 0.0f;
        if (weight_count) {
            total = total_weight(weights, weight_count);
            if (total == 0.0f && held > 0) {
                forget();
                total = total_weight(weights, weight_count);
            }
        }
        const bool weighted = total > 0.0f;
        if (!weighted) {
            const int32_t left = max_index - (int32_t)held;
            total = (float)(left > 1 ? left : 1);
        }
        const float choice = total * rng_unit(&rng);
        float sum = 0.0f;
        int32_t chosen = -1;
        int32_t last = 0;
        for (int32_t i = 0; i < max_index; ++i) {
            if (is_used((uint32_t)i)) continue;
            last = i;
            const float next = sum + (weighted ? weights[(uint32_t)i % weight_count] : 1.0f);
            if (choice >= sum && choice < next) {
                chosen = i;
                break;
            }
            sum = next;
        }
        if (chosen < 0) chosen = last; // rounding, or negative weights
        if (no_repeat > 0) {
            int32_t* ring = history.get(this);
            if (held == (uint32_t)no_repeat) {
                mark((uint32_t)ring[head], false);
                head = (head + 1) % history.count;
                --held;
            }
            ring[(head + held) % history.count] = chosen;
            if (!is_used((uint32_t)chosen)) mark((uint32_t)chosen, true);
            ++held;
        }
        return chosen;
    }
};

RandomGetState::Args random_get_args(const OpCreate& create)
{
    return {create.seed, capacity_of(create, kInArray), 0};
}
uint64_t random_get_state_size(const OpCreate& create)
{
    return build_state<RandomGetState>(nullptr, random_get_args(create));
}
template <typename T>
ages_result random_get_init(const OpCreate& create, const OpContext& ctx)
{
    build_state<RandomGetState>(ctx.state, random_get_args(create));
    element_out<T>(ctx, kValue) = 0;
    int_out(ctx, kIndex) = -1;
    return AGES_OK;
}
template <typename T>
void random_get_reset(const OpContext& ctx)
{
    const RandomGetState::Args args = state_of<RandomGetState>(ctx).args;
    build_state<RandomGetState>(ctx.state, args);
    element_out<T>(ctx, kValue) = 0;
    int_out(ctx, kIndex) = -1;
    clear_trigger(trigger_out(ctx, kOnNext));
    clear_trigger(trigger_out(ctx, kOnReset));
}
template <typename T>
void random_get_execute(const OpContext& ctx)
{
    RandomGetState& s = state_of<RandomGetState>(ctx);
    Trigger& on_next = trigger_out(ctx, kOnNext);
    Trigger& on_reset = trigger_out(ctx, kOnReset);
    on_next.advance_block();
    on_reset.advance_block();
    const ArrayHeader& array = array_in(ctx.inputs, kInArray);
    const ArrayHeader& weights = array_in(ctx.inputs, kWeights);
    const auto ignore = [](int32_t, int32_t) {};

    trigger_in(ctx.inputs, kResetIn).execute_block(ignore, [&](int32_t start, int32_t) {
        if (array.count) {
            s.update(int_in(ctx.inputs, kSeed), array.count, int_in(ctx.inputs, kNoRepeats));
            rng_seed(&s.rng, stream_seed(s.args.node_seed, s.seed));
        }
        on_reset.trigger_frame(start);
    });
    trigger_in(ctx.inputs, kNext).execute_block(ignore, [&](int32_t start, int32_t) {
        if (array.count) {
            s.update(int_in(ctx.inputs, kSeed), array.count, int_in(ctx.inputs, kNoRepeats));
            const int32_t index = s.next_value(weights.data<float>(), weights.count);
            int_out(ctx, kIndex) = index;
            element_out<T>(ctx, kValue) = array.data<T>()[(uint32_t)index % array.count];
        }
        on_next.trigger_frame(start);
    });
}

// ---- shuffle ---------------------------------------------------------------------------------
enum { kShuffleNext, kShuffleNow, kShuffleResetSeed, kShuffleArray, kShuffleSeed, kAutoShuffle };
enum { kShuffleOnNext, kOnShuffle, kOnResetSeed, kShuffleValue };

struct ShuffleState {
    struct Args {
        uint64_t node_seed;
        uint32_t capacity;
        uint32_t _pad0;
    };
    Args args;
    Rng rng;
    int32_t seed;
    int32_t size; // of the array the order was built for
    int32_t current;
    int32_t previous;
    Rel<int32_t> order;

    void build(Carver& carver)
    {
        order = carver.take<int32_t>(args.capacity);
        rng = Rng{};
        seed = -1;
        size = 0;
        current = 0;
        previous = -1;
    }
    void reseed() { rng_seed(&rng, stream_seed(args.node_seed, seed)); }
    // RandRange over [lo, hi].
    int32_t draw(int32_t lo, int32_t hi)
    {
        const int32_t span = hi - lo + 1;
        int32_t offset = (int32_t)(rng_unit(&rng) * (float)span);
        if (offset > span - 1) offset = span - 1;
        return lo + offset;
    }
    void swap(int32_t a, int32_t b)
    {
        int32_t* data = order.get(this);
        const int32_t held = data[a];
        data[a] = data[b];
        data[b] = held;
    }
    void shuffle()
    {
        for (int32_t i = 0; i < size; ++i) swap(i, draw(0, size - 1));
        current = 0;
        if (size > 1 && order.get(this)[0] == previous) swap(0, draw(1, size - 1));
    }
    // A new FArrayIndexShuffler.
    void start(int32_t count)
    {
        size = count < (int32_t)args.capacity ? count : (int32_t)args.capacity;
        current = 0;
        previous = -1;
        reseed();
        for (int32_t i = 0; i < size; ++i) order.get(this)[i] = i;
        shuffle();
    }
};

ShuffleState::Args shuffle_args(const OpCreate& create) { return {create.seed, capacity_of(create, kShuffleArray), 0}; }
uint64_t shuffle_state_size(const OpCreate& create)
{
    return build_state<ShuffleState>(nullptr, shuffle_args(create));
}
template <typename T>
void shuffle_start(const OpContext& ctx, const ShuffleState::Args& args)
{
    build_state<ShuffleState>(ctx.state, args);
    ShuffleState& s = state_of<ShuffleState>(ctx);
    s.seed = int_in(ctx.inputs, kShuffleSeed);
    const ArrayHeader& array = array_in(ctx.inputs, kShuffleArray);
    if (array.count) s.start((int32_t)array.count);
    element_out<T>(ctx, kShuffleValue) = 0;
}
template <typename T>
ages_result shuffle_init(const OpCreate& create, const OpContext& ctx)
{
    shuffle_start<T>(ctx, shuffle_args(create));
    return AGES_OK;
}
template <typename T>
void shuffle_reset(const OpContext& ctx)
{
    const ShuffleState::Args args = state_of<ShuffleState>(ctx).args;
    shuffle_start<T>(ctx, args);
    clear_trigger(trigger_out(ctx, kShuffleOnNext));
    clear_trigger(trigger_out(ctx, kOnShuffle));
    clear_trigger(trigger_out(ctx, kOnResetSeed));
}
template <typename T>
void shuffle_execute(const OpContext& ctx)
{
    ShuffleState& s = state_of<ShuffleState>(ctx);
    // On Next and On Reset Seed are the input triggers themselves (5.9 binds them).
    trigger_out(ctx, kShuffleOnNext) = trigger_in(ctx.inputs, kShuffleNext);
    trigger_out(ctx, kOnResetSeed) = trigger_in(ctx.inputs, kShuffleResetSeed);
    Trigger& on_shuffle = trigger_out(ctx, kOnShuffle);
    on_shuffle.advance_block();

    const ArrayHeader& array = array_in(ctx.inputs, kShuffleArray);
    if (!array.count) return;
    if ((uint32_t)s.size != array.count) s.start((int32_t)array.count);
    if (s.seed != int_in(ctx.inputs, kShuffleSeed)) {
        s.seed = int_in(ctx.inputs, kShuffleSeed);
        s.reseed();
    }
    const auto ignore = [](int32_t, int32_t) {};
    trigger_in(ctx.inputs, kShuffleResetSeed).execute_block(ignore, [&](int32_t, int32_t) { s.reseed(); });
    trigger_in(ctx.inputs, kShuffleNow).execute_block(ignore, [&](int32_t start, int32_t) {
        s.shuffle();
        on_shuffle.trigger_frame(start);
    });
    trigger_in(ctx.inputs, kShuffleNext).execute_block(ignore, [&](int32_t start, int32_t) {
        bool shuffled = false;
        if (s.current >= s.size) {
            if (bool_in(ctx.inputs, kAutoShuffle)) {
                s.shuffle();
                shuffled = true;
            } else {
                s.current = 0;
            }
        }
        s.previous = s.order.get(&s)[s.current];
        element_out<T>(ctx, kShuffleValue) = array.data<T>()[(uint32_t)s.previous % array.count];
        ++s.current;
        if (shuffled) on_shuffle.trigger_frame(start);
    });
}

// ---- vertex data -----------------------------------------------------------------------------
template <int32_t kElement>
struct Vertices {
    static constexpr int32_t kArray = AGES_AG_TYPE_ARRAY | kElement;

    static constexpr OpVertex num_in[] = {vertex("Array", "Input Array.", kArray)};
    static constexpr OpVertex num_out[] = {vertex("Num", "Number of elements in the array.", AGES_AG_TYPE_INT32)};
    static constexpr OpVertex last_out[] = {
        vertex("Last Index", "Last index of the array.", AGES_AG_TYPE_INT32)};
    static constexpr OpVertex get_in[] = {
        trigger_vertex("Trigger", "Trigger to get value."),
        vertex("Array", "Input Array.", kArray),
        int_vertex("Index", "Index in Array.", 0),
    };
    static constexpr OpVertex get_out[] = {vertex("Element", "Value of element at array index.", kElement)};
    static constexpr OpVertex set_in[] = {
        trigger_vertex("Trigger", "Trigger to set value."),
        vertex("Array", "Input Array.", kArray),
        int_vertex("Index", "Index in Array.", 0),
        vertex("Value", "Value to set.", kElement),
    };
    static constexpr OpVertex set_out[] = {vertex("Array", "Array after setting.", kArray)};
    static constexpr OpVertex concat_in[] = {
        trigger_vertex("Trigger", "Trigger to get value."),
        vertex("Left Array", "Input Left Array.", kArray),
        vertex("Right Array", "Input Right Array.", kArray),
    };
    static constexpr OpVertex concat_out[] = {vertex("Array", "Array after concatenation.", kArray)};
    static constexpr OpVertex subset_in[] = {
        trigger_vertex("Trigger", "Trigger to get value."),
        vertex("Array", "Input Array.", kArray),
        int_vertex("Start Index", "First index to include.", 0),
        int_vertex("End Index", "Last index to include.", 0),
    };
    static constexpr OpVertex subset_out[] = {vertex("Array", "Subset of input array.", kArray)};
    static constexpr OpVertex random_in[] = {
        trigger_vertex("Next", "Trigger to get the next value in the randomized array."),
        trigger_vertex("Reset", "Trigger to reset the seed for the randomized array."),
        vertex("In Array", "Input array to randomize.", kArray),
        vertex("Weights",
               "Input array of weights to use for random selection. Will repeat if this array is shorter than the "
               "input array to select from.",
               AGES_AG_TYPE_ARRAY | AGES_AG_TYPE_FLOAT),
        int_vertex("Seed", "Seed to use for the random stream. Set to -1 to use a random seed.", -1),
        int_vertex("No Repeats",
                   "The number of elements to track to avoid repeating in a row. This is clamped to be within half "
                   "the array size. The output will end up repeating a clear pattern if set close to the array size. "
                   "Set to -1 to automatically set to half the array size (which is the maximum no-repeats behavior)",
                   1),
    };
    static constexpr OpVertex random_out[] = {
        trigger_vertex("On Next", "Triggers when the \"Next\" input is triggered."),
        trigger_vertex("On Reset", "Triggers when the \"Reset\" input is triggered."),
        vertex("Value", "Value of the current random element.", kElement),
        vertex("Index", "Array index of the current random element.", AGES_AG_TYPE_INT32),
    };
    static constexpr OpVertex shuffle_in[] = {
        trigger_vertex("Next", "Trigger to get the next value in the shuffled array."),
        trigger_vertex("Shuffle", "Trigger to shuffle the array manually."),
        trigger_vertex("Reset Seed", "Trigger to reset the random seed stream of the shuffle node."),
        vertex("In Array", "Input Array.", kArray),
        int_vertex("Seed", "Seed to use for the the random shuffle.", -1),
        bool_vertex("Auto Shuffle", "Set to true to automatically shuffle when the array has been read.", true),
    };
    static constexpr OpVertex shuffle_out[] = {
        trigger_vertex("On Next", "Triggers when the \"Next\" input is triggered."),
        trigger_vertex("On Shuffle",
                       "Triggers when the \"Shuffle\" input is triggered or if the array is auto-shuffled."),
        trigger_vertex("On Reset Seed", "Triggers when the \"Reset Seed\" input is triggered."),
        vertex("Value", "Value of the current shuffled element.", kElement),
    };
};

#define AGES_ARRAY_OP(op, type, label, text, in, out, size, init, execute, reset)                           \
    {"ages.array." op "." type, "ages.array." op, type, label, "Array", text, 1, 0, 1, 16, in,              \
     count_of(in), count_of(out), out, size, init, execute, reset, nullptr, nullptr}

#define AGES_ARRAY_TYPE(type, label, E, T)                                                                  \
    computed_op<num_compute>("ages.array.num." type, "ages.array.num", type, "Num (" label ")", "Array",    \
                             "Number of elements in the array", Vertices<E>::num_in, Vertices<E>::num_out), \
    computed_op<last_index_compute>("ages.array.last_index." type, "ages.array.last_index", type,           \
                                    "Get Last Index (" label ")", "Array", "Last index of the array",       \
                                    Vertices<E>::num_in, Vertices<E>::last_out),                            \
    AGES_ARRAY_OP("get", type, "Get (" label ")", "Get element at index in array.", Vertices<E>::get_in,    \
                  Vertices<E>::get_out, no_state_size, get_init<T>, get_execute<T>, get_reset<T>),          \
    AGES_ARRAY_OP("set", type, "Set (" label ")", "Set element at index in array.", Vertices<E>::set_in,    \
                  Vertices<E>::set_out, no_state_size, set_init<T>, set_execute<T>, set_reset<T>),          \
    AGES_ARRAY_OP("concatenate", type, "Concatenate (" label ")", "Concatenates two arrays on trigger.",    \
                  Vertices<E>::concat_in, Vertices<E>::concat_out, no_state_size, empty_init,               \
                  concat_execute<T>, empty_reset<T>),                                                       \
    AGES_ARRAY_OP("subset", type, "Subset (" label ")", "Subset array on trigger.", Vertices<E>::subset_in, \
                  Vertices<E>::subset_out, no_state_size, empty_init, subset_execute<T>, empty_reset<T>),   \
    AGES_ARRAY_OP("random_get", type, "Random Get (" label ")",                                             \
                  "Randomly retrieve data from input array using the supplied weights.",                    \
                  Vertices<E>::random_in, Vertices<E>::random_out, random_get_state_size,                   \
                  random_get_init<T>, random_get_execute<T>, random_get_reset<T>),                          \
    AGES_ARRAY_OP("shuffle", type, "Shuffle (" label ")",                                                   \
                  "Output next element of a shuffled array on trigger.", Vertices<E>::shuffle_in,           \
                  Vertices<E>::shuffle_out, shuffle_state_size, shuffle_init<T>, shuffle_execute<T>,        \
                  shuffle_reset<T>)

} // namespace

const OpDesc g_array_ops[40] = {
    AGES_ARRAY_TYPE("float", "Float", AGES_AG_TYPE_FLOAT, uint32_t),
    AGES_ARRAY_TYPE("int32", "Int32", AGES_AG_TYPE_INT32, uint32_t),
    AGES_ARRAY_TYPE("bool", "Bool", AGES_AG_TYPE_BOOL, uint32_t),
    AGES_ARRAY_TYPE("time", "Time", AGES_AG_TYPE_TIME, uint64_t),
    AGES_ARRAY_TYPE("buffer", "Buffer", AGES_AG_TYPE_BUFFER, uint64_t),
};

} // namespace gen
} // namespace ag
} // namespace ages
