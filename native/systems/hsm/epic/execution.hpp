// AGES: derived from Unreal Engine 5.9.0 source, release branch commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/StateTree/Source/StateTreeModule/Private/StateTreeExecutionContext.cpp
//           Engine/Plugins/Runtime/StateTree/Source/StateTreeModule/Public/StateTreeTasksStatus.h
//           Engine/Plugins/Runtime/StateTree/Source/StateTreeModule/Private/StateTreeTasksStatus.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Execution of one hierarchical state machine instance over a compiled,
// already validated tree: state selection, transition triggering and priority,
// enter/exit order and completion handling. Works on flat memory only; tasks are
// run by the host, which sees them as commands.

#pragma once

#include <stdint.h>

#include "ages/ages_hsm.h"

namespace ages {
namespace hsm {

// A validated asset: depth <= AGES_HSM_MAX_DEPTH, tasks on any path <=
// AGES_HSM_MAX_ACTIVE_TASKS, random-order states have at most
// AGES_HSM_MAX_RANDOM_CHILDREN children, and every index is in range.
struct TreeView {
    const ages_hsm_state_def* states;
    const ages_hsm_transition_def* transitions;
    const ages_hsm_task_def* tasks;
    const ages_hsm_condition_def* conditions;
};

struct QueuedEvent {
    uint32_t id;
    uint32_t _pad0;
    uint64_t payload;
};

// Completion status of a task or state. Higher wins when results collide.
enum : uint8_t { COMPLETION_RUNNING = 0, COMPLETION_SUCCEEDED = 1, COMPLETION_FAILED = 2 };

// Everything one instance owns besides its parameters. Plain bytes with no
// implicit padding, so it can be saved as it is.
struct Exec {
    int32_t status;     // AGES_HSM_STATUS_*
    uint32_t path_len;  // 0 = not entered yet (or stopped)
    uint32_t path[AGES_HSM_MAX_DEPTH];
    float time[AGES_HSM_MAX_DEPTH];       // seconds since each state was entered
    uint8_t completion[AGES_HSM_MAX_DEPTH];
    uint8_t task_status[AGES_HSM_MAX_ACTIVE_TASKS]; // active tasks, root first
    uint32_t rng[4];
    uint32_t activation[AGES_HSM_MAX_ACTIVE_TASKS]; // of the active tasks, 0 elsewhere
    uint32_t activations; // last number given out; kept across restarts
    uint32_t _pad0;
    uint32_t event_count;
    uint32_t last_event_id;
    uint64_t last_event_payload;
    QueuedEvent events[AGES_HSM_MAX_EVENTS];
};
static_assert(sizeof(Exec) == 8 + 32 + 32 + 8 + 8 + 16 + 32 + 8 + 16 + 16 * 8, "no implicit padding");

struct CommandSink {
    uint8_t* data;
    uint32_t stride;
    uint32_t count;
    ages_hsm_instance inst;

    void push(int32_t kind, uint32_t state, uint32_t task_index, uint32_t task_kind,
              uint32_t param_offset, uint32_t param_count, uint32_t activation)
    {
        ages_hsm_cmd* c = reinterpret_cast<ages_hsm_cmd*>(data + static_cast<uint64_t>(count) * stride);
        c->inst = inst;
        c->kind = kind;
        c->state = state;
        c->task_index = task_index;
        c->task_kind = task_kind;
        c->param_offset = param_offset;
        c->param_count = param_count;
        c->activation = activation;
        c->_pad0 = 0;
        ++count;
    }
};

inline bool evaluate_condition(const ages_hsm_condition_def& c, const uint32_t* params)
{
    const uint32_t bits = params[c.param];
    if (c.type == AGES_HSM_TYPE_F32) {
        float a, b;
        __builtin_memcpy(&a, &bits, 4);
        __builtin_memcpy(&b, &c.constant_bits, 4);
        switch (c.op) {
        case AGES_HSM_OP_LT: return a < b;
        case AGES_HSM_OP_LE: return a <= b;
        case AGES_HSM_OP_EQ: return a == b;
        case AGES_HSM_OP_NE: return a != b;
        case AGES_HSM_OP_GE: return a >= b;
        case AGES_HSM_OP_GT: return a > b;
        default: return false;
        }
    }
    const int32_t a = static_cast<int32_t>(bits);
    const int32_t b = static_cast<int32_t>(c.constant_bits);
    switch (c.op) {
    case AGES_HSM_OP_LT: return a < b;
    case AGES_HSM_OP_LE: return a <= b;
    case AGES_HSM_OP_EQ: return a == b;
    case AGES_HSM_OP_NE: return a != b;
    case AGES_HSM_OP_GE: return a >= b;
    case AGES_HSM_OP_GT: return a > b;
    default: return false;
    }
}

inline bool conditions_pass(const TreeView& tree, uint32_t begin, uint32_t count, const uint32_t* params)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!evaluate_condition(tree.conditions[begin + i], params))
            return false;
    return true;
}

// A task result from the host. Only the current activation of an active task is
// affected; a failure is not overwritten by a later success.
inline void report_task(const TreeView& tree, Exec& x, uint32_t task_index, uint32_t activation, uint8_t status)
{
    uint32_t slot = 0;
    for (uint32_t level = 0; level < x.path_len; ++level) {
        const ages_hsm_state_def& st = tree.states[x.path[level]];
        if (task_index >= st.task_begin && task_index - st.task_begin < st.task_count) {
            slot += task_index - st.task_begin;
            if (x.activation[slot] == activation && status > x.task_status[slot])
                x.task_status[slot] = status;
            return;
        }
        slot += st.task_count;
    }
}

// Rand: uint32_t operator()(uint32_t bound) returning a value in [0, bound).
template <class Rand>
class Context {
public:
    Context(const TreeView& tree, Exec& x, const uint32_t* params, CommandSink& sink, Rand& rand)
        : tree_(tree), x_(x), params_(params), sink_(sink), rand_(rand) {}

    void tick(float dt)
    {
        if (x_.status != AGES_HSM_STATUS_RUNNING) {
            x_.event_count = 0;
            return;
        }
        if (x_.path_len == 0) {
            // Start: enter only. Queued events wait for the first evaluation.
            Selection s;
            if (!select(0, s)) {
                x_.status = AGES_HSM_STATUS_FAILED;
                x_.event_count = 0;
                return;
            }
            enter(s);
            return;
        }
        for (uint32_t i = 0; i < x_.path_len; ++i)
            x_.time[i] += dt;
        mark_completion();
        for (uint32_t step = 0; step < AGES_HSM_MAX_TRANSITIONS_PER_TICK; ++step) {
            Request r = {};
            if (!trigger_transitions(r))
                break;
            apply(r);
            x_.event_count = 0; // events are visible to one evaluation
            if (r.restart || x_.status != AGES_HSM_STATUS_RUNNING)
                break;
            mark_completion(); // a path with no tasks completes at once
            if (!any_completed())
                break;
        }
        x_.event_count = 0;
    }

private:
    struct Selection {
        uint32_t path[AGES_HSM_MAX_DEPTH];
        uint32_t len;
        uint32_t keep; // leading states that stay active
    };

    struct Request {
        Selection sel;
        uint32_t target;
        int32_t priority;
        bool valid;
        bool restart;
        uint32_t event_id;
        uint64_t event_payload;
    };

    static bool is_completion_target(uint32_t target)
    {
        return target == AGES_HSM_TARGET_SUCCEEDED || target == AGES_HSM_TARGET_FAILED;
    }

    bool enter_conditions(uint32_t state) const
    {
        const ages_hsm_state_def& st = tree_.states[state];
        return conditions_pass(tree_, st.enter_cond_begin, st.enter_cond_count, params_);
    }

    bool try_child(Selection& s, uint32_t child)
    {
        if (!enter_conditions(child))
            return false;
        s.path[s.len++] = child;
        if (select_children(s))
            return true;
        --s.len;
        return false;
    }

    // Behaviour-tree style: the last selected state picks the first child (in
    // order, or at random) that can itself be selected down to a leaf.
    bool select_children(Selection& s)
    {
        const ages_hsm_state_def& st = tree_.states[s.path[s.len - 1]];
        if (st.child_count == 0)
            return true;
        if (s.len >= AGES_HSM_MAX_DEPTH)
            return false;
        if (st.flags & AGES_HSM_STATE_RANDOM_CHILDREN) {
            uint16_t order[AGES_HSM_MAX_RANDOM_CHILDREN];
            uint32_t n = st.child_count <= AGES_HSM_MAX_RANDOM_CHILDREN ? st.child_count : AGES_HSM_MAX_RANDOM_CHILDREN;
            for (uint32_t i = 0; i < n; ++i)
                order[i] = static_cast<uint16_t>(i);
            while (n > 0) {
                const uint32_t pick = rand_(n);
                if (try_child(s, st.child_begin + order[pick]))
                    return true;
                order[pick] = order[--n];
            }
            return false;
        }
        for (uint32_t i = 0; i < st.child_count; ++i)
            if (try_child(s, st.child_begin + i))
                return true;
        return false;
    }

    // Path from the root to `target`, then down into its children. Active states
    // strictly above the target stay (unless completed) and are not re-tested;
    // the target and everything below it is entered again.
    bool select(uint32_t target, Selection& s)
    {
        uint32_t chain[AGES_HSM_MAX_DEPTH];
        uint32_t n = 0;
        for (uint32_t i = target; i != AGES_HSM_NONE && n < AGES_HSM_MAX_DEPTH; i = tree_.states[i].parent)
            chain[n++] = i;
        for (uint32_t i = 0; i < n / 2; ++i) {
            const uint32_t t = chain[i];
            chain[i] = chain[n - 1 - i];
            chain[n - 1 - i] = t;
        }
        uint32_t keep = 0;
        while (keep + 1 < n && keep < x_.path_len && x_.path[keep] == chain[keep]
               && x_.completion[keep] == COMPLETION_RUNNING)
            ++keep;
        s.len = 0;
        s.keep = keep;
        for (uint32_t i = 0; i < n; ++i) {
            if (i >= keep && !enter_conditions(chain[i]))
                return false;
            s.path[s.len++] = chain[i];
        }
        return select_children(s);
    }

    bool request(Request& r, const ages_hsm_transition_def& t)
    {
        Selection s;
        s.len = 0;
        s.keep = 0;
        if (!is_completion_target(t.target) && !select(t.target, s))
            return false;
        r.sel = s;
        r.target = t.target;
        r.priority = t.priority;
        r.valid = true;
        r.restart = false;
        r.event_id = 0;
        r.event_payload = 0;
        return true;
    }

    void consume_event(uint32_t index)
    {
        for (uint32_t i = index + 1; i < x_.event_count; ++i)
            x_.events[i - 1] = x_.events[i];
        --x_.event_count;
    }

    bool trigger_transitions(Request& r)
    {
        r.valid = false;
        r.restart = false;
        r.priority = 0;
        // Leaf to root. A later (shallower, or later in the list) transition
        // only replaces the chosen one with a strictly higher priority.
        for (uint32_t level = x_.path_len; level-- > 0;) {
            const ages_hsm_state_def& st = tree_.states[x_.path[level]];
            for (uint32_t k = 0; k < st.transition_count; ++k) {
                const ages_hsm_transition_def& t = tree_.transitions[st.transition_begin + k];
                if (t.trigger == AGES_HSM_TRIGGER_TASKS_SUCCEEDED || t.trigger == AGES_HSM_TRIGGER_TASKS_FAILED)
                    continue;
                if (r.valid && t.priority <= r.priority)
                    continue;
                if (t.trigger == AGES_HSM_TRIGGER_EVENT) {
                    for (uint32_t e = 0; e < x_.event_count; ++e) {
                        if (x_.events[e].id != t.event_id)
                            continue;
                        if (!conditions_pass(tree_, t.cond_begin, t.cond_count, params_) || !request(r, t))
                            continue;
                        r.event_id = x_.events[e].id;
                        r.event_payload = x_.events[e].payload;
                        consume_event(e);
                        break;
                    }
                    continue;
                }
                if (t.trigger == AGES_HSM_TRIGGER_TIMEOUT && !(x_.time[level] >= t.seconds))
                    continue;
                if (!conditions_pass(tree_, t.cond_begin, t.cond_count, params_))
                    continue;
                request(r, t);
            }
        }
        // Completion transitions compete on the same terms: start at the topmost
        // completed state and walk up.
        uint32_t first = 0;
        while (first < x_.path_len && x_.completion[first] == COMPLETION_RUNNING)
            ++first;
        if (first == x_.path_len)
            return r.valid;
        const int32_t wanted = x_.completion[first] == COMPLETION_SUCCEEDED
            ? AGES_HSM_TRIGGER_TASKS_SUCCEEDED : AGES_HSM_TRIGGER_TASKS_FAILED;
        for (uint32_t level = first + 1; level-- > 0;) {
            const ages_hsm_state_def& st = tree_.states[x_.path[level]];
            for (uint32_t k = 0; k < st.transition_count; ++k) {
                const ages_hsm_transition_def& t = tree_.transitions[st.transition_begin + k];
                if (t.trigger != wanted || (r.valid && t.priority <= r.priority))
                    continue;
                if (!conditions_pass(tree_, t.cond_begin, t.cond_count, params_))
                    continue;
                request(r, t);
            }
        }
        if (r.valid)
            return true;
        // Nobody handles the completion: start again from the root.
        ages_hsm_transition_def restart = {};
        restart.target = 0;
        if (!request(r, restart)) {
            ages_hsm_transition_def fail = {};
            fail.target = AGES_HSM_TARGET_FAILED;
            request(r, fail);
        }
        r.restart = true;
        return true;
    }

    // A state completes from its tasks: by default the first success, with
    // COMPLETE_ALL once all succeeded; any failure fails it. When no active state
    // has a task, the leaf succeeds.
    void mark_completion()
    {
        uint32_t slot = 0;
        for (uint32_t level = 0; level < x_.path_len; ++level) {
            const ages_hsm_state_def& st = tree_.states[x_.path[level]];
            if (x_.completion[level] == COMPLETION_RUNNING && st.task_count > 0) {
                uint32_t succeeded = 0, failed = 0;
                for (uint32_t i = 0; i < st.task_count; ++i) {
                    succeeded += x_.task_status[slot + i] == COMPLETION_SUCCEEDED;
                    failed += x_.task_status[slot + i] == COMPLETION_FAILED;
                }
                const uint32_t needed = (st.flags & AGES_HSM_STATE_COMPLETE_ALL) ? st.task_count : 1u;
                if (failed)
                    x_.completion[level] = COMPLETION_FAILED;
                else if (succeeded >= needed)
                    x_.completion[level] = COMPLETION_SUCCEEDED;
            }
            slot += st.task_count;
        }
        if (slot == 0 && x_.path_len > 0 && x_.completion[x_.path_len - 1] == COMPLETION_RUNNING)
            x_.completion[x_.path_len - 1] = COMPLETION_SUCCEEDED;
    }

    bool any_completed() const
    {
        for (uint32_t level = 0; level < x_.path_len; ++level)
            if (x_.completion[level] != COMPLETION_RUNNING)
                return true;
        return false;
    }

    // Where the tasks of the state at `level` start among the active tasks.
    uint32_t task_slot(uint32_t level) const
    {
        uint32_t slot = 0;
        for (uint32_t i = 0; i < level; ++i)
            slot += tree_.states[x_.path[i]].task_count;
        return slot;
    }

    // Leaf first: a state's tasks in reverse, then the state.
    void exit_from(uint32_t keep)
    {
        for (uint32_t level = x_.path_len; level-- > keep;) {
            const uint32_t state = x_.path[level];
            const ages_hsm_state_def& st = tree_.states[state];
            const uint32_t slot = task_slot(level);
            for (uint32_t i = st.task_count; i-- > 0;) {
                const ages_hsm_task_def& task = tree_.tasks[st.task_begin + i];
                sink_.push(AGES_HSM_CMD_TASK_EXIT, state, st.task_begin + i, task.kind, task.param_offset,
                           task.param_count, x_.activation[slot + i]);
            }
            sink_.push(AGES_HSM_CMD_STATE_EXIT, state, AGES_HSM_NONE, 0, 0, 0, 0);
            x_.path[level] = 0;
            x_.time[level] = 0.0f;
            x_.completion[level] = COMPLETION_RUNNING;
        }
        x_.path_len = keep < x_.path_len ? keep : x_.path_len;
        for (uint32_t i = task_slot(x_.path_len); i < AGES_HSM_MAX_ACTIVE_TASKS; ++i) {
            x_.task_status[i] = COMPLETION_RUNNING;
            x_.activation[i] = 0;
        }
    }

    // Root first: the state, then its tasks.
    void enter(const Selection& s)
    {
        for (uint32_t level = s.keep; level < s.len; ++level) {
            const uint32_t state = s.path[level];
            const ages_hsm_state_def& st = tree_.states[state];
            x_.path[level] = state;
            x_.time[level] = 0.0f;
            x_.completion[level] = COMPLETION_RUNNING;
            x_.path_len = level + 1;
            sink_.push(AGES_HSM_CMD_STATE_ENTER, state, AGES_HSM_NONE, 0, 0, 0, 0);
            const uint32_t slot = task_slot(level);
            for (uint32_t i = 0; i < st.task_count; ++i) {
                const ages_hsm_task_def& task = tree_.tasks[st.task_begin + i];
                if (++x_.activations == 0)
                    ++x_.activations; // 0 means "none"
                x_.activation[slot + i] = x_.activations;
                sink_.push(AGES_HSM_CMD_TASK_ENTER, state, st.task_begin + i, task.kind, task.param_offset,
                           task.param_count, x_.activations);
            }
        }
    }

    void apply(const Request& r)
    {
        if (r.event_id != 0) {
            x_.last_event_id = r.event_id;
            x_.last_event_payload = r.event_payload;
        }
        if (is_completion_target(r.target)) {
            exit_from(0);
            x_.status = r.target == AGES_HSM_TARGET_SUCCEEDED ? AGES_HSM_STATUS_SUCCEEDED : AGES_HSM_STATUS_FAILED;
            return;
        }
        exit_from(r.sel.keep);
        enter(r.sel);
    }

    const TreeView& tree_;
    Exec& x_;
    const uint32_t* params_;
    CommandSink& sink_;
    Rand& rand_;
};

} // namespace hsm
} // namespace ages
