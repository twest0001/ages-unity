// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundTrigger{Accumulator,Any,Coin,
//           Compare,Control,Counter,Delay,Once,OnThreshold,OnValueChange,Pipe,Repeat,Route,Select,Sequence,Toggle}Node.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Public/MetasoundTrigger{Accumulator,Compare}Node.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundStandardNodes/Private/MetasoundDebugTriggerOnNanNode.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Operator classes become op functions over POD state; the registered arities
//    and data types are one constant op table.
//  - A trigger slot holds 64 frames per block; later frames are dropped.
//  - Trigger Pipe holds 512 pending triggers; more are dropped.
//  - Trigger Delay and Pipe: a negative or NaN time is zero, a huge one is held
//    to 2^30 frames. A NaN Repeat period counts as one sample.
//  - Trigger Chance draws from ages::ag::Rng, seeded as the random nodes are.
//  - Trigger On Nan has its own description (5.9's repeats the Trigger Once
//    text).
//  - Vertex data in constant tables; names are ours.
#include "epic/dsp/dsp_math.hpp"
#include "epic/nodes/gen_common.hpp"
#include "epic/nodes/gen_ops.hpp"

namespace ages {
namespace ag {
namespace gen {

namespace {

constexpr auto ignore = [](int32_t, int32_t) {};

template <typename F>
inline void on_triggers(const Trigger& trigger, F on)
{
    trigger.execute_block(ignore, on);
}

// Reset of an op whose only members are its trigger outputs [0, kCount).
template <int kCount>
void clear_outputs(const OpContext& ctx)
{
    for (int i = 0; i < kCount; ++i) clear_trigger(trigger_out(ctx, i));
}

// ---- accumulate ------------------------------------------------------------------------
// Inputs In 0..N-1, Auto Reset.
struct AccumulateState {
    uint32_t triggered; // bit i: input i has fired
    int32_t output_triggered;
};

template <int N>
void accumulate_execute(const OpContext& ctx)
{
    AccumulateState& s = state_of<AccumulateState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const bool auto_reset = bool_in(ctx.inputs, N);
    if (s.output_triggered && !auto_reset) return;

    for (int i = 0; i < N; ++i) {
        on_triggers(trigger_in(ctx.inputs, i), [&](int32_t start, int32_t) {
            s.triggered |= 1u << i;
            if (s.triggered != (1u << N) - 1u) return;
            if (auto_reset) {
                s.triggered = 0;
                s.output_triggered = 0;
            }
            if (!s.output_triggered) {
                out.trigger_frame(start);
                s.output_triggered = 1;
            }
        });
    }
}

uint64_t accumulate_state_size(const OpCreate&) { return sizeof(AccumulateState); }
ages_result accumulate_init(const OpCreate&, const OpContext& ctx)
{
    state_of<AccumulateState>(ctx) = {0, 0};
    return AGES_OK;
}
void accumulate_reset(const OpContext& ctx)
{
    state_of<AccumulateState>(ctx) = {0, 0};
    clear_outputs<1>(ctx);
}

// ---- any ----------------------------------------------------------------------------------
template <int N>
void any_execute(const OpContext& ctx)
{
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    for (int i = 0; i < N; ++i)
        on_triggers(trigger_in(ctx.inputs, i), [&](int32_t start, int32_t) { out.trigger_frame(start); });
}

// ---- chance -------------------------------------------------------------------------------
enum { kChanceTrigger, kChanceReset, kChanceSeed, kProbability };

uint64_t chance_state_size(const OpCreate&) { return sizeof(SeededRng); }
ages_result chance_init(const OpCreate& create, const OpContext& ctx)
{
    SeededRng& s = state_of<SeededRng>(ctx);
    s.node_seed = create.seed;
    s.evaluate_seed(int_in(create.inputs, kChanceSeed), false);
    return AGES_OK;
}
void chance_execute(const OpContext& ctx)
{
    SeededRng& s = state_of<SeededRng>(ctx);
    Trigger& heads = trigger_out(ctx, 0);
    Trigger& tails = trigger_out(ctx, 1);
    heads.advance_block();
    tails.advance_block();
    on_triggers(trigger_in(ctx.inputs, kChanceReset), [&](int32_t, int32_t) {
        s.evaluate_seed(int_in(ctx.inputs, kChanceSeed), true);
    });
    on_triggers(trigger_in(ctx.inputs, kChanceTrigger), [&](int32_t start, int32_t) {
        // FRandRange(smallest positive float, 1).
        constexpr float kLowest = 1.17549435e-38f;
        const float value = kLowest + (1.0f - kLowest) * rng_unit(&s.rng);
        if (value <= float_in(ctx.inputs, kProbability)) heads.trigger_frame(start);
        else tails.trigger_frame(start);
    });
}
void chance_reset(const OpContext& ctx)
{
    state_of<SeededRng>(ctx).evaluate_seed(int_in(ctx.inputs, kChanceSeed), false);
    clear_outputs<2>(ctx);
}

// ---- compare ------------------------------------------------------------------------------
enum { kCompare, kCompareA, kCompareB, kCompareType };
enum { kEquals, kNotEquals, kLessThan, kGreaterThan, kLessThanOrEquals, kGreaterThanOrEquals };

template <typename T>
bool compare_values(int32_t type, T a, T b)
{
    switch (type) {
    case kEquals: return a == b;
    case kNotEquals: return a != b;
    case kLessThan: return a < b;
    case kGreaterThan: return a > b;
    case kLessThanOrEquals: return a <= b;
    case kGreaterThanOrEquals: return a >= b;
    default: return false;
    }
}

template <typename T> T value_in(const void* const* inputs, int i) { return *static_cast<const T*>(inputs[i]); }

template <typename T>
void compare_execute(const OpContext& ctx)
{
    Trigger& is_true = trigger_out(ctx, 0);
    Trigger& is_false = trigger_out(ctx, 1);
    is_true.advance_block();
    is_false.advance_block();
    on_triggers(trigger_in(ctx.inputs, kCompare), [&](int32_t start, int32_t) {
        const bool result = compare_values(int_in(ctx.inputs, kCompareType), value_in<T>(ctx.inputs, kCompareA),
                                           value_in<T>(ctx.inputs, kCompareB));
        if (result) is_true.trigger_frame(start);
        else is_false.trigger_frame(start);
    });
}

// ---- gate and once ------------------------------------------------------------------------
struct GateState {
    int32_t open;
};
uint64_t gate_state_size(const OpCreate&) { return sizeof(GateState); }

enum { kGateIn, kGateOpen, kGateClose, kGateToggle, kGateStartClosed };

ages_result gate_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<GateState>(ctx).open = !bool_in(create.inputs, kGateStartClosed);
    return AGES_OK;
}
void gate_execute(const OpContext& ctx)
{
    GateState& s = state_of<GateState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    on_triggers(trigger_in(ctx.inputs, kGateOpen), [&](int32_t, int32_t) { s.open = 1; });
    on_triggers(trigger_in(ctx.inputs, kGateClose), [&](int32_t, int32_t) { s.open = 0; });
    on_triggers(trigger_in(ctx.inputs, kGateToggle), [&](int32_t, int32_t) { s.open = !s.open; });
    on_triggers(trigger_in(ctx.inputs, kGateIn), [&](int32_t start, int32_t) {
        if (s.open) out.trigger_frame(start);
    });
}
void gate_reset(const OpContext& ctx)
{
    state_of<GateState>(ctx).open = !bool_in(ctx.inputs, kGateStartClosed);
    clear_outputs<1>(ctx);
}

enum { kOnceIn, kOnceReset, kOnceStartClosed };

ages_result once_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<GateState>(ctx).open = !bool_in(create.inputs, kOnceStartClosed);
    return AGES_OK;
}
void once_execute(const OpContext& ctx)
{
    GateState& s = state_of<GateState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    on_triggers(trigger_in(ctx.inputs, kOnceIn), [&](int32_t start, int32_t) {
        if (s.open) {
            s.open = 0;
            out.trigger_frame(start);
        }
    });
    on_triggers(trigger_in(ctx.inputs, kOnceReset), [&](int32_t, int32_t) { s.open = 1; });
}
void once_reset(const OpContext& ctx)
{
    state_of<GateState>(ctx).open = !bool_in(ctx.inputs, kOnceStartClosed);
    clear_outputs<1>(ctx);
}

// ---- counter ---------------------------------------------------------------------------
enum { kCounterIn, kCounterReset, kStartValue, kStepSize, kResetCount };
enum { kOnTriggerOut, kOnResetOut, kCountOut, kValueOut };

struct CounterState {
    int32_t count;
    int32_t first;
};
uint64_t counter_state_size(const OpCreate&) { return sizeof(CounterState); }

ages_result counter_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<CounterState>(ctx) = {0, 1};
    float_out(ctx, kValueOut) = float_in(create.inputs, kStartValue);
    int_out(ctx, kCountOut) = 0;
    return AGES_OK;
}
void counter_execute(const OpContext& ctx)
{
    CounterState& s = state_of<CounterState>(ctx);
    Trigger& on_trigger = trigger_out(ctx, kOnTriggerOut);
    Trigger& on_reset = trigger_out(ctx, kOnResetOut);
    on_reset.advance_block();
    on_trigger.advance_block();
    const int32_t reset_count = dsp::max_of((int32_t)0, int_in(ctx.inputs, kResetCount));

    on_triggers(trigger_in(ctx.inputs, kCounterReset), [&](int32_t start, int32_t) {
        s.count = 0;
        int_out(ctx, kCountOut) = 0;
        float_out(ctx, kValueOut) = float_in(ctx.inputs, kStartValue);
        s.first = 1;
        on_reset.trigger_frame(start);
    });
    on_triggers(trigger_in(ctx.inputs, kCounterIn), [&](int32_t start, int32_t) {
        s.count = (int32_t)((uint32_t)s.count + 1u);
        if (s.first) {
            s.count = 1;
            float_out(ctx, kValueOut) = float_in(ctx.inputs, kStartValue);
            s.first = 0;
        } else if (reset_count > 0 && s.count > reset_count) {
            s.count = 1;
            float_out(ctx, kValueOut) = float_in(ctx.inputs, kStartValue);
            on_reset.trigger_frame(start);
        } else {
            float_out(ctx, kValueOut) += float_in(ctx.inputs, kStepSize);
        }
        int_out(ctx, kCountOut) = s.count;
        on_trigger.trigger_frame(start);
    });
}
void counter_reset(const OpContext& ctx)
{
    state_of<CounterState>(ctx) = {0, 1};
    float_out(ctx, kValueOut) = float_in(ctx.inputs, kStartValue);
    int_out(ctx, kCountOut) = 0;
    clear_outputs<2>(ctx);
}

// ---- delay and pipe ------------------------------------------------------------------------
enum { kDelayIn, kDelayReset, kDelayTime };
constexpr double kMaxDelayFrames = 1073741824.0;

inline double delay_frames(const OpContext& ctx)
{
    const double frames = time_in(ctx.inputs, kDelayTime) * (double)ctx.settings->sample_rate;
    if (!(frames > 0.0)) return 0.0;
    return frames < kMaxDelayFrames ? frames : kMaxDelayFrames;
}

// The pending trigger lives in the output slot: no state.
void delay_execute(const OpContext& ctx)
{
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    on_triggers(trigger_in(ctx.inputs, kDelayIn), [&](int32_t start, int32_t) {
        const int32_t frame = (int32_t)__builtin_floor(delay_frames(ctx) + 0.5) + start;
        out.remove_after(start);
        out.trigger_frame(frame);
    });
    on_triggers(trigger_in(ctx.inputs, kDelayReset), [&](int32_t start, int32_t) { out.remove_after(start); });
}

constexpr uint32_t kPipeCapacity = 512;
struct PipeState {
    uint32_t count;
    uint32_t _pad0;
    int64_t until[kPipeCapacity]; // frames from the top of the block
};
uint64_t pipe_state_size(const OpCreate&) { return sizeof(PipeState); }

void pipe_clear(PipeState& s)
{
    s.count = 0;
    s._pad0 = 0;
    for (int64_t& until : s.until) until = 0;
}
ages_result pipe_init(const OpCreate&, const OpContext& ctx)
{
    pipe_clear(state_of<PipeState>(ctx));
    return AGES_OK;
}
void pipe_remove(PipeState& s, uint32_t i)
{
    s.until[i] = s.until[--s.count];
    s.until[s.count] = 0;
}
void pipe_execute(const OpContext& ctx)
{
    PipeState& s = state_of<PipeState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const int64_t block = ctx.settings->block_frames;

    on_triggers(trigger_in(ctx.inputs, kDelayIn), [&](int32_t start, int32_t) {
        const int64_t until = (int64_t)((double)start + delay_frames(ctx));
        for (uint32_t i = 0; i < s.count; ++i)
            if (s.until[i] == until) return; // AddUnique
        if (s.count < kPipeCapacity) s.until[s.count++] = until;
    });
    on_triggers(trigger_in(ctx.inputs, kDelayReset), [&](int32_t start, int32_t) {
        for (uint32_t i = s.count; i-- > 0;)
            if (s.until[i] - block >= start) pipe_remove(s, i);
    });
    for (uint32_t i = s.count; i-- > 0;) {
        const int64_t remaining = s.until[i] - block;
        if (remaining >= 0) {
            s.until[i] -= block;
        } else {
            out.trigger_frame((int32_t)(remaining + block));
            pipe_remove(s, i);
        }
    }
}
void pipe_reset(const OpContext& ctx)
{
    pipe_clear(state_of<PipeState>(ctx));
    clear_outputs<1>(ctx);
}

// ---- on threshold ----------------------------------------------------------------------------
enum { kThresholdIn, kThreshold, kThresholdType };
enum { kRisingEdge, kFallingEdge, kAbsThreshold };

struct ThresholdState {
    float last_float;
    int32_t last_int;
    int32_t triggered;
};
uint64_t threshold_state_size(const OpCreate&) { return sizeof(ThresholdState); }
ages_result threshold_init(const OpCreate&, const OpContext& ctx)
{
    state_of<ThresholdState>(ctx) = {0.0f, 0, 0};
    return AGES_OK;
}
void threshold_reset(const OpContext& ctx)
{
    state_of<ThresholdState>(ctx) = {0.0f, 0, 0};
    clear_outputs<1>(ctx);
}

// One sample: edge types compare against the last one; the absolute type keeps a flag.
template <typename T>
void threshold_sample(Trigger& out, int32_t type, T previous, T current, T threshold, float threshold_squared,
                      int32_t& triggered, int32_t frame)
{
    if (type == kAbsThreshold) {
        const float squared = (float)current * (float)current;
        if (squared > threshold_squared && !triggered) {
            triggered = 1;
            out.trigger_frame(frame);
        } else if (squared < threshold_squared && triggered) {
            triggered = 0;
        }
    } else if (type == kFallingEdge) {
        if (!(previous < threshold) && current < threshold) out.trigger_frame(frame);
    } else {
        if (!(previous > threshold) && current > threshold) out.trigger_frame(frame);
    }
}

void threshold_audio_execute(const OpContext& ctx)
{
    ThresholdState& s = state_of<ThresholdState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const int32_t type = int_in(ctx.inputs, kThresholdType);
    const float threshold = float_in(ctx.inputs, kThreshold);
    const float* in = audio_in(ctx.inputs, kThresholdIn);
    float previous = s.last_float;
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) {
        threshold_sample(out, type, previous, in[i], threshold, threshold * threshold, s.triggered, i);
        previous = in[i];
    }
    if (type != kAbsThreshold) s.last_float = previous;
}
void threshold_float_execute(const OpContext& ctx)
{
    ThresholdState& s = state_of<ThresholdState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const int32_t type = int_in(ctx.inputs, kThresholdType);
    const float threshold = float_in(ctx.inputs, kThreshold);
    const float value = float_in(ctx.inputs, kThresholdIn);
    threshold_sample(out, type, s.last_float, value, threshold, threshold * threshold, s.triggered, 0);
    if (type != kAbsThreshold) s.last_float = value;
}
void threshold_int_execute(const OpContext& ctx)
{
    ThresholdState& s = state_of<ThresholdState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const int32_t type = int_in(ctx.inputs, kThresholdType);
    const int32_t threshold = int_in(ctx.inputs, kThreshold);
    const int32_t value = int_in(ctx.inputs, kThresholdIn);
    const float squared = (float)((int64_t)threshold * (int64_t)threshold);
    threshold_sample(out, type, s.last_int, value, threshold, squared, s.triggered, 0);
    if (type != kAbsThreshold) s.last_int = value;
}

// ---- on value change -------------------------------------------------------------------------
template <typename T> struct ChangeState {
    T previous;
};
template <typename T>
uint64_t change_state_size(const OpCreate&) { return sizeof(ChangeState<T>); }
template <typename T>
ages_result change_init(const OpCreate& create, const OpContext& ctx)
{
    state_of<ChangeState<T>>(ctx).previous = value_in<T>(create.inputs, 0);
    return AGES_OK;
}
inline bool same_value(float a, float b) { return dsp::is_nearly_equal(a, b); }
inline bool same_value(int32_t a, int32_t b) { return a == b; }
template <typename T>
void change_execute(const OpContext& ctx)
{
    ChangeState<T>& s = state_of<ChangeState<T>>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const T value = value_in<T>(ctx.inputs, 0);
    if (!same_value(value, s.previous)) {
        s.previous = value;
        out.trigger_frame(0);
    }
}
template <typename T>
void change_reset(const OpContext& ctx)
{
    state_of<ChangeState<T>>(ctx).previous = value_in<T>(ctx.inputs, 0);
    clear_outputs<1>(ctx);
}

// ---- repeat --------------------------------------------------------------------------------
enum { kStart, kStop, kPeriod, kNumRepeats };

struct RepeatState {
    double sample_counter;
    int32_t enabled;
    int32_t current_repeats;
};

uint64_t repeat_state_size(const OpCreate&) { return sizeof(RepeatState); }
ages_result repeat_init(const OpCreate&, const OpContext& ctx)
{
    state_of<RepeatState>(ctx) = {0.0, 0, 0};
    return AGES_OK;
}
void repeat_execute(const OpContext& ctx)
{
    RepeatState& s = state_of<RepeatState>(ctx);
    on_triggers(trigger_in(ctx.inputs, kStart), [&](int32_t, int32_t) {
        s.enabled = 1;
        s.sample_counter = 0.0;
        s.current_repeats = 0;
    });
    on_triggers(trigger_in(ctx.inputs, kStop), [&](int32_t, int32_t) { s.enabled = 0; });

    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    if (!s.enabled) return;

    double period = (time_in(ctx.inputs, kPeriod) * 1000.0 / 1000.0) * (double)ctx.settings->sample_rate;
    period = period > 1.0 ? period : 1.0;
    const double block = (double)ctx.settings->block_frames;
    const int32_t num_repeats = int_in(ctx.inputs, kNumRepeats);
    while (s.sample_counter <= block) {
        if (num_repeats != 0 && s.current_repeats >= num_repeats) {
            s.enabled = 0;
            break;
        }
        out.trigger_frame((int32_t)__builtin_floor(s.sample_counter + 0.5));
        s.sample_counter += period;
        // Wraps only after 2^31 repeats; Num Repeats 0 never reads it.
        s.current_repeats = (int32_t)((uint32_t)s.current_repeats + 1u);
    }
    s.sample_counter -= block;
}
void repeat_reset(const OpContext& ctx)
{
    state_of<RepeatState>(ctx) = {0.0, 0, 0};
    clear_outputs<1>(ctx);
}

// ---- route ------------------------------------------------------------------------------------
// Inputs Set 0, Value 0, Set 1, Value 1, ...
struct RouteState {
    int32_t index;
};
uint64_t route_state_size(const OpCreate&) { return sizeof(RouteState); }

enum class RouteType { Word, Time, Audio }; // float, int32 and bool are one word

template <int N, RouteType kType>
void route_update(const OpContext& ctx)
{
    RouteState& s = state_of<RouteState>(ctx);
    for (int i = 0; i < N; ++i) {
        on_triggers(trigger_in(ctx.inputs, 2 * i), [&](int32_t start, int32_t) {
            s.index = i;
            trigger_out(ctx, 0).trigger_frame(start);
        });
    }
    const void* from = ctx.inputs[2 * s.index + 1];
    if constexpr (kType == RouteType::Word)
        *static_cast<int32_t*>(ctx.outputs[1]) = *static_cast<const int32_t*>(from);
    else if constexpr (kType == RouteType::Time)
        *static_cast<double*>(ctx.outputs[1]) = *static_cast<const double*>(from);
    else
        copy_audio(static_cast<const float*>(from), audio_out(ctx, 1), ctx.settings->block_frames);
}
template <int N, RouteType kType>
ages_result route_init(const OpCreate&, const OpContext& ctx)
{
    state_of<RouteState>(ctx).index = 0;
    route_update<N, kType>(ctx);
    return AGES_OK;
}
template <int N, RouteType kType>
void route_execute(const OpContext& ctx)
{
    trigger_out(ctx, 0).advance_block();
    route_update<N, kType>(ctx);
}
template <int N, RouteType kType>
void route_reset(const OpContext& ctx)
{
    clear_outputs<1>(ctx);
    state_of<RouteState>(ctx).index = 0;
    route_update<N, kType>(ctx);
}

// ---- select and sequence ---------------------------------------------------------------------
template <int N>
void select_execute(const OpContext& ctx)
{
    for (int i = 0; i < N; ++i) trigger_out(ctx, i).advance_block();
    on_triggers(trigger_in(ctx.inputs, 0), [&](int32_t start, int32_t) {
        const int32_t index = int_in(ctx.inputs, 1);
        if (index >= 0 && index < N) trigger_out(ctx, index).trigger_frame(start);
    });
}

enum { kSequenceIn, kSequenceReset, kSequenceLoop };
struct SequenceState {
    int32_t index;
};
uint64_t sequence_state_size(const OpCreate&) { return sizeof(SequenceState); }
ages_result sequence_init(const OpCreate&, const OpContext& ctx)
{
    state_of<SequenceState>(ctx).index = 0;
    return AGES_OK;
}
template <int N>
void sequence_execute(const OpContext& ctx)
{
    SequenceState& s = state_of<SequenceState>(ctx);
    for (int i = 0; i < N; ++i) trigger_out(ctx, i).advance_block();
    on_triggers(trigger_in(ctx.inputs, kSequenceReset), [&](int32_t, int32_t) { s.index = 0; });
    on_triggers(trigger_in(ctx.inputs, kSequenceIn), [&](int32_t start, int32_t) {
        if (s.index < N) {
            trigger_out(ctx, s.index).trigger_frame(start);
            ++s.index;
        }
        if (bool_in(ctx.inputs, kSequenceLoop) && s.index >= N) s.index = 0;
    });
}
template <int N>
void sequence_reset(const OpContext& ctx)
{
    state_of<SequenceState>(ctx).index = 0;
    clear_outputs<N>(ctx);
}

// ---- toggle ----------------------------------------------------------------------------------
enum { kToggleOn, kToggleOff, kToggleInit };

ages_result toggle_init(const OpCreate& create, const OpContext& ctx)
{
    int_out(ctx, 1) = bool_in(create.inputs, kToggleInit) ? 1 : 0;
    return AGES_OK;
}
void toggle_execute(const OpContext& ctx)
{
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    on_triggers(trigger_in(ctx.inputs, kToggleOn), [&](int32_t start, int32_t) {
        int_out(ctx, 1) = 1;
        out.trigger_frame(start);
    });
    on_triggers(trigger_in(ctx.inputs, kToggleOff), [&](int32_t start, int32_t) {
        int_out(ctx, 1) = 0;
        out.trigger_frame(start);
    });
}
void toggle_reset(const OpContext& ctx)
{
    clear_outputs<1>(ctx);
    int_out(ctx, 1) = bool_in(ctx.inputs, kToggleInit) ? 1 : 0;
}

// ---- trigger on NaN ------------------------------------------------------------------------
struct NanState {
    int32_t has_triggered;
};
uint64_t nan_state_size(const OpCreate&) { return sizeof(NanState); }
ages_result nan_init(const OpCreate&, const OpContext& ctx)
{
    state_of<NanState>(ctx).has_triggered = 0;
    return AGES_OK;
}
void nan_execute(const OpContext& ctx)
{
    NanState& s = state_of<NanState>(ctx);
    Trigger& out = trigger_out(ctx, 0);
    out.advance_block();
    const bool once = bool_in(ctx.inputs, 1);
    const float* in = audio_in(ctx.inputs, 0);
    for (int32_t i = 0; i < ctx.settings->block_frames; ++i) {
        // x - x is 0 only for a finite x.
        if (!(once && s.has_triggered) && !(in[i] - in[i] == 0.0f)) {
            out.trigger_frame(i);
            s.has_triggered = 1;
        }
    }
}
void nan_reset(const OpContext& ctx)
{
    state_of<NanState>(ctx).has_triggered = 0;
    clear_outputs<1>(ctx);
}

// ---- vertex data ------------------------------------------------------------------------------
#define AGES_EACH8(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7)

#define AGES_ACCUMULATE_IN(i)                                                                                  \
    trigger_vertex("In " #i, "Trigger " #i " input. All trigger inputs must be triggered before the output "   \
                             "trigger is hit."),
#define AGES_ANY_IN(i)                                                                                         \
    trigger_vertex("In " #i, "Trigger " #i " input. The output trigger is hit when any of the input triggers " \
                             "are hit."),
#define AGES_SELECT_OUT(i) trigger_vertex("Out " #i, "Trigger Output " #i "."),
#define AGES_SEQUENCE_OUT(i) trigger_vertex("Out " #i, "Trigger Output " #i " in the sequence."),

constexpr OpVertex kAccumulateEach[8] = {AGES_EACH8(AGES_ACCUMULATE_IN)};
constexpr OpVertex kAnyInputs[8] = {AGES_EACH8(AGES_ANY_IN)};
constexpr OpVertex kSelectOutputs[8] = {AGES_EACH8(AGES_SELECT_OUT)};
constexpr OpVertex kSequenceOutputs[8] = {AGES_EACH8(AGES_SEQUENCE_OUT)};

template <int N>
struct AccumulateInputs {
    OpVertex v[N + 1];
};
template <int N>
constexpr AccumulateInputs<N> accumulate_inputs()
{
    AccumulateInputs<N> t{};
    for (int i = 0; i < N; ++i) t.v[i] = kAccumulateEach[i];
    t.v[N] = bool_vertex("Auto Reset", "Input trigger resets the trigger accumulation count.", false);
    return t;
}
template <int N>
constexpr AccumulateInputs<N> kAccumulateInputs = accumulate_inputs<N>();

constexpr OpVertex kAccumulateOutputs[] = {trigger_vertex(
    "Out", "Triggered when all input triggers have been triggered. Call Reset to reset the state or use \"Auto "
           "Reset\".")};
constexpr OpVertex kAnyOutputs[] = {
    trigger_vertex("Out", "Triggered when any of the input triggers have been triggered. ")};

constexpr OpVertex kChanceInputs[] = {
    trigger_vertex("Trigger", "Input trigger."),
    vertex("Reset",
           "Trigger to reset the random sequence with the supplied seed. Useful to get randomized repetition.",
           AGES_AG_TYPE_TRIGGER, 0, AGES_AG_VERTEX_ADVANCED),
    int_vertex("Seed", "The seed value to use for the random node. Set to -1 to use a random seed.", -1,
               AGES_AG_VERTEX_ADVANCED),
    float_vertex("Probability",
                 "Probability that the output trigger will get called. 1.0 is always heads, 0.0 is always tails, "
                 "and 0.5 is a 50% chance for either.",
                 1.0f),
};
constexpr OpVertex kChanceOutputs[] = {
    trigger_vertex("Heads", "The first possible output trigger, chosen with Probability chance."),
    vertex("Tails", "The second possible output trigger, chosen with (1-Probability) chance).",
           AGES_AG_TYPE_TRIGGER, 0, AGES_AG_VERTEX_ADVANCED),
};

constexpr OpVertex kCompareTrigger = trigger_vertex("Compare", "Trigger to compare A and B.");
constexpr const char* kCompareAText = "The first value, A, to compare against.";
constexpr const char* kCompareBText = "The first value, B, to compare against.";
constexpr OpVertex kCompareTypeIn =
    enum_vertex("Type", "How to compare A and B.", "ages.enum.trigger_compare_type", kEquals);
constexpr OpVertex kCompareIntInputs[] = {kCompareTrigger, int_vertex("A", kCompareAText, 0),
                                          int_vertex("B", kCompareBText, 0), kCompareTypeIn};
constexpr OpVertex kCompareFloatInputs[] = {kCompareTrigger, float_vertex("A", kCompareAText, 0.0f),
                                            float_vertex("B", kCompareBText, 0.0f), kCompareTypeIn};
constexpr OpVertex kCompareBoolInputs[] = {kCompareTrigger, bool_vertex("A", kCompareAText, false),
                                           bool_vertex("B", kCompareBText, false), kCompareTypeIn};
constexpr OpVertex kCompareOutputs[] = {
    trigger_vertex("True", "Output trigger for when the comparison is true."),
    trigger_vertex("False", "Output trigger for when the comparison is false."),
};

constexpr OpVertex kGateInputs[] = {
    trigger_vertex("Trigger In", "The input trigger. This will pass through if the node is open."),
    trigger_vertex("Open", "Once Triggered, allows triggers to pass through."),
    trigger_vertex("Close", "Once triggered, prevents all triggers from passing through."),
    trigger_vertex("Toggle", "Once triggered, opens the node if closed, and closes the node if opened."),
    bool_vertex("Start Closed", "Whether the node should be closed when the graph begins.", true),
};
constexpr OpVertex kOnceInputs[] = {
    trigger_vertex("Trigger In",
                   "The input trigger. After the first time this is triggered, no subsequent triggers will pass "
                   "through."),
    trigger_vertex("Reset", "When triggered, opens the node to allow another trigger through."),
    bool_vertex("Start Closed", "Whether the node should be closed when the graph begins.", false),
};
constexpr OpVertex kGateOutputs[] = {trigger_vertex("Trigger Out", "The output trigger.")};

constexpr OpVertex kCounterInputs[] = {
    trigger_vertex("In", "Trigger Input to count."),
    trigger_vertex("Reset", "Resets the counter to zero and the value back to the start value."),
    float_vertex("Start Value", "The value to set the ouput to on init and reset.", 0.0f),
    float_vertex("Step Size", "The value to add to the current value for each input trigger. Can be negative.", 1.0f),
    int_vertex("Reset Count",
               "The number of input triggers to automatically set the count back to Start Count. If 0, won't "
               "auto-reset.",
               0),
};
constexpr OpVertex kCounterOutputs[] = {
    trigger_vertex("On Trigger", "Triggered when the input is triggered."),
    trigger_vertex("On Reset",
                   "Triggered when the input reset trigger is triggered or if the counter automatically resets."),
    vertex("Count", "The current raw trigger count (i.e. number of times the input trigger has been triggered).",
           AGES_AG_TYPE_INT32),
    vertex("Value", "The current value of the node given the starting value and step size.", AGES_AG_TYPE_FLOAT),
};

constexpr OpVertex kDelayInputs[] = {
    trigger_vertex("In", "Input trigger which results in a delayed trigger."),
    trigger_vertex("Reset", "Resets the trigger delay, clearing the execution task if pending."),
    time_vertex("Delay Time", "Time to delay and execute deferred trigger in seconds.", 1.0f),
};
constexpr OpVertex kDelayOutputs[] = {trigger_vertex("Out", "The delayed output trigger.")};
constexpr OpVertex kPipeInputs[] = {
    trigger_vertex("In", "Trigger to execute at a future time by the given delay amount."),
    trigger_vertex("Reset", "Resets the trigger delay, clearing any pending execution tasks."),
    time_vertex("Delay Time", "Time to delay and execute deferred input trigger execution(s) in seconds.", 1.0f),
};
constexpr OpVertex kPipeOutputs[] = {trigger_vertex("Out", "The delayed output trigger(s).")};

constexpr OpVertex kThresholdTypeIn =
    enum_vertex("Type", "Trigger Threshold Type", "ages.enum.trigger_threshold_type", kRisingEdge);
constexpr OpVertex kThresholdAudioInputs[] = {audio_vertex("In", "Input"),
                                              float_vertex("Threshold", "Trigger Threshold", 0.85f),
                                              kThresholdTypeIn};
constexpr OpVertex kThresholdFloatInputs[] = {float_vertex("In", "Input", 0.0f),
                                              float_vertex("Threshold", "Trigger Threshold", 0.85f),
                                              kThresholdTypeIn};
constexpr OpVertex kThresholdIntInputs[] = {int_vertex("In", "Input", 0),
                                            int_vertex("Threshold", "Trigger Threshold", 1), kThresholdTypeIn};
constexpr OpVertex kThresholdOutputs[] = {trigger_vertex("Out", "Output")};

constexpr const char* kChangeText = "The input value to watch. Whenever this changes, the output trigger is sent.";
constexpr OpVertex kChangeIntInputs[] = {int_vertex("Value", kChangeText, 1)};
constexpr OpVertex kChangeFloatInputs[] = {float_vertex("Value", kChangeText, 1.0f)};
constexpr OpVertex kChangeBoolInputs[] = {bool_vertex("Value", kChangeText, true)};
constexpr OpVertex kChangeOutputs[] = {trigger_vertex("Trigger", "The output trigger.")};

constexpr OpVertex kRepeatInputs[] = {
    trigger_vertex("Start", "Starts executing periodic output triggers."),
    trigger_vertex("Stop", "Stops executing periodic output triggers."),
    time_vertex("Period", "The period to trigger in seconds.", 0.2f),
    int_vertex("Num Repeats",
               "The number of times to repeat. When set to 0, will repeat indefinitely until stopped.", 0),
};
constexpr OpVertex kRepeatOutputs[] = {trigger_vertex("RepeatOut", "The periodically generated output trigger.")};

#define AGES_ROUTE_SET_FIRST                                                                                  \
    trigger_vertex("Set 0", "The input trigger 0 to cause the corresponding input value to route to the "     \
                            "output value. This trigger is the default output.")
#define AGES_ROUTE_SET(i)                                                                                     \
    trigger_vertex("Set " #i, "The input trigger " #i " to cause the corresponding input value to route to "  \
                              "the output value.")
#define AGES_ROUTE_TEXT(i) "The input value (" #i ") to route to the output when triggered by Set " #i "."
#define AGES_ROUTE_TABLE(NAME, MAKE)                                                                          \
    constexpr OpVertex NAME[16] = {AGES_ROUTE_SET_FIRST, MAKE(0), AGES_ROUTE_SET(1), MAKE(1),                 \
                                   AGES_ROUTE_SET(2),    MAKE(2), AGES_ROUTE_SET(3), MAKE(3),                 \
                                   AGES_ROUTE_SET(4),    MAKE(4), AGES_ROUTE_SET(5), MAKE(5),                 \
                                   AGES_ROUTE_SET(6),    MAKE(6), AGES_ROUTE_SET(7), MAKE(7)}
#define AGES_ROUTE_FLOAT(i) float_vertex("Value " #i, AGES_ROUTE_TEXT(i), 0.0f)
#define AGES_ROUTE_INT(i) int_vertex("Value " #i, AGES_ROUTE_TEXT(i), 0)
#define AGES_ROUTE_TIME(i) time_vertex("Value " #i, AGES_ROUTE_TEXT(i), 0.0)
#define AGES_ROUTE_BOOL(i) bool_vertex("Value " #i, AGES_ROUTE_TEXT(i), false)
#define AGES_ROUTE_AUDIO(i) audio_vertex("Value " #i, AGES_ROUTE_TEXT(i))
AGES_ROUTE_TABLE(kRouteFloatInputs, AGES_ROUTE_FLOAT);
AGES_ROUTE_TABLE(kRouteIntInputs, AGES_ROUTE_INT);
AGES_ROUTE_TABLE(kRouteTimeInputs, AGES_ROUTE_TIME);
AGES_ROUTE_TABLE(kRouteBoolInputs, AGES_ROUTE_BOOL);
AGES_ROUTE_TABLE(kRouteAudioInputs, AGES_ROUTE_AUDIO);

constexpr OpVertex kOnSet = trigger_vertex("On Set", "Triggered when any of the input triggers are set.");
constexpr const char* kRouteValueText = "The output value set by the input triggers.";
constexpr OpVertex kRouteFloatOutputs[] = {kOnSet, vertex("Value", kRouteValueText, AGES_AG_TYPE_FLOAT)};
constexpr OpVertex kRouteIntOutputs[] = {kOnSet, vertex("Value", kRouteValueText, AGES_AG_TYPE_INT32)};
constexpr OpVertex kRouteTimeOutputs[] = {kOnSet, vertex("Value", kRouteValueText, AGES_AG_TYPE_TIME)};
constexpr OpVertex kRouteBoolOutputs[] = {kOnSet, vertex("Value", kRouteValueText, AGES_AG_TYPE_BOOL)};
constexpr OpVertex kRouteAudioOutputs[] = {kOnSet, vertex("Value", kRouteValueText, AGES_AG_TYPE_AUDIO)};

constexpr OpVertex kSelectInputs[] = {
    trigger_vertex("In", "Input trigger."),
    int_vertex("Index", "The output index to trigger. Values outside the range are ignored.", 1),
};
constexpr OpVertex kSequenceInputs[] = {
    trigger_vertex("In", "Input trigger."),
    trigger_vertex("Reset", "Resets the sequence. When triggered, the next trigger will be Out 0."),
    bool_vertex("Loop",
                "Whether the sequence will automatically loop back to Out 0 after all triggers have been called.",
                true),
};

constexpr OpVertex kToggleInputs[] = {
    trigger_vertex("On", "Trigger to toggle gate output to 1."),
    trigger_vertex("Off", "Trigger to toggle gate output to 0."),
    bool_vertex("Init", "Initial value of the output gate.", false),
};
constexpr OpVertex kToggleOutputs[] = {
    trigger_vertex("Out", "Triggers output when gate is toggled."),
    vertex("Value", "Current output value of the toggle.", AGES_AG_TYPE_BOOL),
};

constexpr OpVertex kNanInputs[] = {
    audio_vertex("Audio In", "The Audio Buffer to be evaluated for NANs."),
    bool_vertex("Trigger Once",
                "Whether we should trigger for every NAN, or just once for the lifetime of the graph instance",
                false),
};
constexpr OpVertex kNanOutputs[] = {trigger_vertex("Trigger Out", "Trigger output on the audio frame containing the Nan")};

constexpr EnumEntryDesc kCompareTypes[] = {
    {kEquals, 0, "Equals", "Equals"},
    {kNotEquals, 0, "NotEquals", "Not Equals"},
    {kLessThan, 0, "LessThan", "Less Than"},
    {kGreaterThan, 0, "GreaterThan", "Greater Than"},
    {kLessThanOrEquals, 0, "LessThanOrEquals", "Less Than Or Equals"},
    {kGreaterThanOrEquals, 0, "GreaterThanOrEquals", "Greater Than Or Equals"},
};
constexpr EnumEntryDesc kThresholdTypes[] = {
    {kRisingEdge, 0, "RisingEdge", "Rising Edge"},
    {kFallingEdge, 0, "FallingEdge", "Falling Edge"},
    {kAbsThreshold, 0, "AbsThreshold", "Abs Threshold"},
};

// ---- op table entries -----------------------------------------------------------------------
using StateSize = uint64_t (*)(const OpCreate&);
using Init = ages_result (*)(const OpCreate&, const OpContext&);
using Run = void (*)(const OpContext&);

constexpr OpDesc trigger_op(const char* name, const char* base, const char* variant, const char* display,
                            const char* description, const OpVertex* inputs, uint32_t input_count,
                            const OpVertex* outputs, uint32_t output_count, StateSize state_size, Init init,
                            Run execute, Run reset)
{
    return {name, base, variant, display, "Trigger", description, 1, 0, 1, 16, inputs, input_count, output_count,
            outputs, state_size, init, execute, reset, nullptr, nullptr};
}

#define AGES_ACCUMULATE(n)                                                                                    \
    trigger_op("ages.trigger.accumulate." #n, "ages.trigger.accumulate", #n, "Trigger Accumulate (" #n ")",   \
               "Will trigger output once all input triggers have been hit at some point in the past.",        \
               kAccumulateInputs<n>.v, n + 1, kAccumulateOutputs, 1, accumulate_state_size, accumulate_init,  \
               accumulate_execute<n>, accumulate_reset)
#define AGES_ANY(n)                                                                                           \
    trigger_op("ages.trigger.any." #n, "ages.trigger.any", #n, "Trigger Any (" #n ")",                        \
               "Will trigger output on any of the input triggers.", kAnyInputs, n, kAnyOutputs, 1,            \
               no_state_size, no_state_init, any_execute<n>, clear_outputs<1>)
#define AGES_SELECT(n)                                                                                        \
    trigger_op("ages.trigger.select." #n, "ages.trigger.select", #n, "Trigger Select (" #n ")",               \
               "Passes triggers through to the currently selected output trigger.", kSelectInputs, 2,         \
               kSelectOutputs, n, no_state_size, no_state_init, select_execute<n>, clear_outputs<n>)
#define AGES_SEQUENCE(n)                                                                                      \
    trigger_op("ages.trigger.sequence." #n, "ages.trigger.sequence", #n, "Trigger Sequence (" #n ")",         \
               "Each time this node is triggered, it sends the next output trigger in the sequence.",         \
               kSequenceInputs, 3, kSequenceOutputs, n, sequence_state_size, sequence_init,                   \
               sequence_execute<n>, sequence_reset<n>)
#define AGES_ROUTE(type, label, inputs, outputs, kind, n)                                                     \
    trigger_op("ages.trigger.route." type "." #n, "ages.trigger.route", type "." #n,                          \
               "Trigger Route (" label ", " #n ")",                                                           \
               "Allows routing different values to the same output pin depending on trigger inputs.",         \
               inputs, 2 * n, outputs, 2, route_state_size, route_init<n, RouteType::kind>,                   \
               route_execute<n, RouteType::kind>, route_reset<n, RouteType::kind>)
#define AGES_ROUTES(type, label, inputs, outputs, kind)                                                       \
    AGES_ROUTE(type, label, inputs, outputs, kind, 2), AGES_ROUTE(type, label, inputs, outputs, kind, 3),     \
    AGES_ROUTE(type, label, inputs, outputs, kind, 4), AGES_ROUTE(type, label, inputs, outputs, kind, 5),     \
    AGES_ROUTE(type, label, inputs, outputs, kind, 6), AGES_ROUTE(type, label, inputs, outputs, kind, 7),     \
    AGES_ROUTE(type, label, inputs, outputs, kind, 8)
#define AGES_COMPARE(type, label, inputs, T)                                                                  \
    trigger_op("ages.trigger.compare." type, "ages.trigger.compare", type, "Trigger Compare (" label ")",     \
               "Output triggers (True or False) based on comparing inputs, A and B.", inputs, 4,              \
               kCompareOutputs, 2, no_state_size, no_state_init, compare_execute<T>, clear_outputs<2>)
#define AGES_THRESHOLD(type, label, inputs, run)                                                              \
    trigger_op("ages.trigger.on_threshold." type, "ages.trigger.on_threshold", type,                          \
               "Trigger On Threshold (" label ")", "Trigger when input passes a given threshold.", inputs, 3, \
               kThresholdOutputs, 1, threshold_state_size, threshold_init, run, threshold_reset)
#define AGES_CHANGE(type, label, inputs, T)                                                                   \
    trigger_op("ages.trigger.on_change." type, "ages.trigger.on_change", type,                                \
               "Trigger On Value Change (" label ")", "Triggers when a given value changes.", inputs, 1,      \
               kChangeOutputs, 1, change_state_size<T>, change_init<T>, change_execute<T>, change_reset<T>)

} // namespace

const EnumDesc g_trigger_enums[2] = {
    {"ages.enum.trigger_compare_type", kCompareTypes, count_of(kCompareTypes), 0},
    {"ages.enum.trigger_threshold_type", kThresholdTypes, count_of(kThresholdTypes), 0},
};

const OpDesc g_trigger_ops[82] = {
    trigger_op("ages.trigger.repeat", "ages.trigger.repeat", "", "Trigger Repeat",
               "Emits a trigger periodically based on the period duration given.", kRepeatInputs, 4,
               kRepeatOutputs, 1, repeat_state_size, repeat_init, repeat_execute, repeat_reset),
    AGES_ACCUMULATE(1), AGES_ACCUMULATE(2), AGES_ACCUMULATE(3), AGES_ACCUMULATE(4),
    AGES_ACCUMULATE(5), AGES_ACCUMULATE(6), AGES_ACCUMULATE(7), AGES_ACCUMULATE(8),
    AGES_ANY(2), AGES_ANY(3), AGES_ANY(4), AGES_ANY(5), AGES_ANY(6), AGES_ANY(7), AGES_ANY(8),
    trigger_op("ages.trigger.filter", "ages.trigger.filter", "", "Trigger Chance",
               "When triggered, Heads has the given probability chance to trigger, otherwise it's Tail.",
               kChanceInputs, 4, kChanceOutputs, 2, chance_state_size, chance_init, chance_execute, chance_reset),
    AGES_COMPARE("int32", "Int32", kCompareIntInputs, int32_t),
    AGES_COMPARE("float", "Float", kCompareFloatInputs, float),
    AGES_COMPARE("bool", "Bool", kCompareBoolInputs, int32_t),
    trigger_op("ages.trigger.gate", "ages.trigger.gate", "", "Trigger Control",
               "Control whether input triggers are passed through.", kGateInputs, 5, kGateOutputs, 1,
               gate_state_size, gate_init, gate_execute, gate_reset),
    trigger_op("ages.trigger.once", "ages.trigger.once", "", "Trigger Once",
               "Sends an output trigger the first time the node is triggered, and ignores all others (can be "
               "re-opened).",
               kOnceInputs, 3, kGateOutputs, 1, gate_state_size, once_init, once_execute, once_reset),
    trigger_op("ages.trigger.counter", "ages.trigger.counter", "", "Trigger Counter",
               "Counts the trigger inputs. Supports a start count value, counting by a step size, and auto "
               "resetting back to the start count.",
               kCounterInputs, 5, kCounterOutputs, 4, counter_state_size, counter_init, counter_execute,
               counter_reset),
    trigger_op("ages.trigger.delay", "ages.trigger.delay", "", "Trigger Delay",
               "Executes output trigger after the given delay time from the most recent execution of the input "
               "trigger .",
               kDelayInputs, 3, kDelayOutputs, 1, no_state_size, no_state_init, delay_execute, clear_outputs<1>),
    trigger_op("ages.trigger.pipe", "ages.trigger.pipe", "", "Trigger Pipe",
               "Delays execution of the input trigger(s) by the given delay for all input trigger executions.",
               kPipeInputs, 3, kPipeOutputs, 1, pipe_state_size, pipe_init, pipe_execute, pipe_reset),
    AGES_THRESHOLD("audio", "Audio", kThresholdAudioInputs, threshold_audio_execute),
    AGES_THRESHOLD("float", "Float", kThresholdFloatInputs, threshold_float_execute),
    AGES_THRESHOLD("int32", "Int32", kThresholdIntInputs, threshold_int_execute),
    AGES_CHANGE("int32", "Int32", kChangeIntInputs, int32_t),
    AGES_CHANGE("float", "Float", kChangeFloatInputs, float),
    AGES_CHANGE("bool", "Bool", kChangeBoolInputs, int32_t),
    AGES_ROUTES("int32", "Int32", kRouteIntInputs, kRouteIntOutputs, Word),
    AGES_ROUTES("float", "Float", kRouteFloatInputs, kRouteFloatOutputs, Word),
    AGES_ROUTES("time", "Time", kRouteTimeInputs, kRouteTimeOutputs, Time),
    AGES_ROUTES("bool", "Bool", kRouteBoolInputs, kRouteBoolOutputs, Word),
    AGES_ROUTES("audio", "Audio", kRouteAudioInputs, kRouteAudioOutputs, Audio),
    AGES_SELECT(2), AGES_SELECT(3), AGES_SELECT(4), AGES_SELECT(5), AGES_SELECT(6), AGES_SELECT(7), AGES_SELECT(8),
    AGES_SEQUENCE(2), AGES_SEQUENCE(3), AGES_SEQUENCE(4), AGES_SEQUENCE(5),
    AGES_SEQUENCE(6), AGES_SEQUENCE(7), AGES_SEQUENCE(8),
    trigger_op("ages.trigger.toggle", "ages.trigger.toggle", "", "Trigger Toggle", "Toggles a boolean value on or off.",
               kToggleInputs, 3, kToggleOutputs, 2, no_state_size, toggle_init, toggle_execute, toggle_reset),
    trigger_op("ages.debug.trigger_on_nan", "ages.debug.trigger_on_nan", "", "Trigger On Nan",
               "Triggers on audio frames that are not finite numbers.", kNanInputs, 2, kNanOutputs, 1,
               nan_state_size, nan_init, nan_execute, nan_reset),
};

} // namespace gen
} // namespace ag
} // namespace ages
