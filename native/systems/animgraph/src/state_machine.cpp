// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "state_machine.hpp"

#include <string.h>

#include "ages/animcore/math.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr uint32_t kDefaultMaxTransitions = 3;
constexpr uint32_t kMaxConduitChain = 4;

// Marks every node that feeds the state whose output node is `output`,
// including the states of machines nested inside it.
void mark_state(const FrameUpdate& u, int32_t output)
{
    const GraphView& v = u.g.view;
    memset(u.marks, 0, v.node_count);
    if (output < 0) return;
    u.marks[output] = 1;
    for (uint32_t i = uint32_t(output) + 1; i-- > 0;) {
        if (!u.marks[i]) continue;
        const ages_ag_node& n = v.nodes[i];
        for (uint32_t k = 0; k < n.input_count; ++k) u.marks[v.inputs[n.first_input + k]] = 1;
        if (n.kind == AGES_AG_NODE_STATE_MACHINE) {
            const ages_ag_machine& m = v.machines[n.extra_first];
            for (uint32_t s = 0; s < m.state_count; ++s) {
                const int32_t out = v.states[m.first_state + s].output_node;
                if (out >= 0) u.marks[out] = 1;
            }
        }
    }
}

// The player that stands for a state's time: the clip or blend space that had
// the most weight. -1 if the state has none.
int32_t main_player(const FrameUpdate& u, int32_t output)
{
    mark_state(u, output);
    int32_t best = -1;
    for (uint32_t i = 0; i < u.g.view.node_count; ++i) {
        const int32_t kind = u.g.view.nodes[i].kind;
        if (!u.marks[i] || (kind != AGES_AG_NODE_CLIP && kind != AGES_AG_NODE_BLEND_SPACE)) continue;
        if (best < 0 || u.in.nodes[i].weight > u.in.nodes[best].weight) best = int32_t(i);
    }
    return best;
}

// Seconds and fraction left of a state's main player; false if there is none or
// it has not started.
bool time_left(const FrameUpdate& u, int32_t output, float* seconds, float* fraction)
{
    const int32_t p = main_player(u, output);
    if (p < 0 || !(u.in.nodes[p].flags & kNodeStarted)) return false;
    float length = 0.0f, at = 0.0f;
    if (u.g.view.nodes[p].kind == AGES_AG_NODE_CLIP) {
        anim::ClipView clip;
        if (!u.c.registry.clip(u.g.node_assets[p], &clip)) return false;
        length = clip.duration;
        at = u.in.nodes[p].time;
    } else {
        length = u.in.nodes[p].duration;
        at = u.in.nodes[p].time * length;  // normalized playhead
    }
    *seconds = anim::maxf(0.0f, length - at);
    *fraction = length > 0.0f ? anim::saturate(*seconds / length) : 0.0f;
    return true;
}

bool compare(float a, int32_t op, float b)
{
    switch (op) {
    case AGES_AG_OP_EQ: return a == b;
    case AGES_AG_OP_NE: return a != b;
    case AGES_AG_OP_LT: return a < b;
    case AGES_AG_OP_LE: return a <= b;
    case AGES_AG_OP_GT: return a > b;
    case AGES_AG_OP_GE: return a >= b;
    }
    return false;
}

bool condition_true(const FrameUpdate& u, const ages_ag_condition& k, int32_t source_output,
                    float time_in_state)
{
    float seconds = 0.0f, fraction = 0.0f;
    switch (k.kind) {
    case AGES_AG_COND_PARAM:
        return !u.consumed[k.param] && compare(u.in.params[k.param], k.op, k.value);
    case AGES_AG_COND_TIME_IN_STATE: return compare(time_in_state, k.op, k.value);
    case AGES_AG_COND_TIME_LEFT:
        return time_left(u, source_output, &seconds, &fraction) && compare(seconds, k.op, k.value);
    case AGES_AG_COND_FRACTION_LEFT:
        return time_left(u, source_output, &seconds, &fraction) && compare(fraction, k.op, k.value);
    case AGES_AG_COND_SLOT_ACTIVE:
        return compare(montage_slot_active(u.c.registry, u.in.montages, k.name_id) ? 1.0f : 0.0f, k.op,
                       k.value);
    case AGES_AG_COND_CURVE: {  // the instance's output curves of the last advanced frame
        float value = 0.0f;
        for (uint32_t i = 0; i < u.in.curve_count; ++i)
            if (u.in.curve_ids[i] == k.name_id) value = u.in.curves[i];
        return compare(value, k.op, k.value);
    }
    }
    return false;
}

// Conditions of one group are ANDed, groups are ORed (they are sorted).
bool rule_true(const FrameUpdate& u, const ages_ag_transition& t, int32_t source_output, float time_in_state)
{
    uint32_t i = 0;
    while (i < t.condition_count) {
        const uint32_t group = u.g.view.conditions[t.first_condition + i].group;
        bool all = true;
        for (; i < t.condition_count && u.g.view.conditions[t.first_condition + i].group == group; ++i)
            all = all && condition_true(u, u.g.view.conditions[t.first_condition + i], source_output,
                                        time_in_state);
        if (all) return true;
    }
    if (t.flags & AGES_AG_TRANSITION_AUTOMATIC) {
        float seconds = 0.0f, fraction = 0.0f;
        if (time_left(u, source_output, &seconds, &fraction) && seconds <= t.duration) return true;
    }
    return false;
}

void consume_triggers(FrameUpdate& u, const ages_ag_transition& t)
{
    for (uint32_t i = 0; i < t.condition_count; ++i) {
        const ages_ag_condition& k = u.g.view.conditions[t.first_condition + i];
        if (k.kind == AGES_AG_COND_PARAM && u.g.view.params[k.param].type == AGES_AG_PARAM_TRIGGER &&
            u.in.params[k.param] != 0.0f)
            u.consumed[k.param] = 1;
    }
}

// The best open exit of `state` (lowest priority, then order), following
// conduits. Returns the transition that decides the blend (the first hop) and the
// state it ends in; chain gets every hop, for trigger consumption.
bool find_exit(const FrameUpdate& u, const ages_ag_machine& machine, uint32_t state, int32_t source_output,
               float time_in_state, uint32_t depth, uint32_t* chain, uint32_t* chain_count,
               uint32_t* target)
{
    const GraphView& v = u.g.view;
    const ages_ag_state& s = v.states[machine.first_state + state];
    // Try the exits in (priority, index) order without sorting.
    bool have_last = false;
    int32_t last_priority = 0;
    uint32_t last_index = 0;
    for (;;) {
        int32_t best = -1;
        for (uint32_t k = 0; k < s.transition_count; ++k) {
            const ages_ag_transition& t = v.transitions[s.first_transition + k];
            if (have_last && (t.priority < last_priority || (t.priority == last_priority && k <= last_index)))
                continue;
            if (best < 0 || t.priority < v.transitions[s.first_transition + best].priority) best = int32_t(k);
        }
        if (best < 0) return false;
        const uint32_t index = s.first_transition + uint32_t(best);
        const ages_ag_transition& t = v.transitions[index];
        have_last = true;
        last_priority = t.priority;
        last_index = uint32_t(best);
        if (!rule_true(u, t, source_output, time_in_state)) continue;
        chain[depth] = index;
        if (v.states[machine.first_state + t.to_state].flags & AGES_AG_STATE_CONDUIT) {
            if (depth + 1 < kMaxConduitChain &&
                find_exit(u, machine, t.to_state, source_output, time_in_state, depth + 1, chain,
                          chain_count, target))
                return true;
            continue;
        }
        *chain_count = depth + 1;
        *target = t.to_state;
        return true;
    }
}

// Restart the players of an entered state that were not already playing (all of
// them with RESET_ON_ENTRY).
void enter_state(FrameUpdate& u, const ages_ag_machine& machine, uint32_t state)
{
    const ages_ag_state& s = u.g.view.states[machine.first_state + state];
    mark_state(u, s.output_node);
    const bool always = (s.flags & AGES_AG_STATE_RESET_ON_ENTRY) != 0;
    for (uint32_t i = 0; i < u.g.view.node_count; ++i) {
        if (!u.marks[i]) continue;
        NodeState& n = u.in.nodes[i];
        if (always || !(n.flags & kNodeRelevant)) n.flags &= ~kNodeStarted;
    }
    u.events->push(u.in.graph, s.name_id, AGES_AG_EVENT_STATE_ENTERED, AGES_ANIM_EVENT_INSTANT, 0.0f, 1.0f, 0);
}

}  // namespace

float transition_alpha(const ActiveTransition& t)
{
    if (!(t.duration > 0.0f)) return 1.0f;
    return anim::ease(t.ease, anim::saturate(t.elapsed / t.duration));
}

uint32_t machine_weights(const MachineState& m, StateWeight out[kMaxStateWeights])
{
    out[0] = {m.count ? m.running[0].from : m.active, 1.0f};
    uint32_t n = 1;
    for (uint32_t k = 0; k < m.count; ++k) {
        const float a = transition_alpha(m.running[k]);
        for (uint32_t i = 0; i < n; ++i) out[i].weight *= 1.0f - a;
        uint32_t i = 0;
        while (i < n && out[i].state != m.running[k].to) ++i;
        if (i == n) out[n++] = {m.running[k].to, 0.0f};
        out[i].weight += a;
    }
    return n;
}

void update_machine(FrameUpdate& u, uint32_t node, uint32_t machine_index, bool was_relevant)
{
    const GraphView& v = u.g.view;
    const ages_ag_machine& machine = v.machines[machine_index];
    MachineState& m = u.in.machines[machine_index];
    (void)node;

    bool first_update = false;
    if (!m.initialized || (!was_relevant && !(machine.flags & AGES_AG_MACHINE_NO_RESET))) {
        first_update = true;
        memset(&m, 0, sizeof m);
        m.initialized = 1;
        m.active = machine.entry_state;
        enter_state(u, machine, m.active);
    }
    if (!u.advance) return;
    m.time_in_state += u.dt;

    // Advance the running blends. A finished blend hides everything before it.
    auto advance_blends = [&m, &u]() {
        for (uint32_t k = 0; k < m.count; ++k) m.running[k].elapsed += u.dt;
        for (uint32_t k = m.count; k-- > 0;) {
            if (m.running[k].elapsed < m.running[k].duration) continue;
            const uint32_t keep = m.count - (k + 1);
            if (keep) memmove(m.running, m.running + k + 1, keep * sizeof m.running[0]);
            memset(m.running + keep, 0, (AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS - keep) * sizeof m.running[0]);
            m.count = keep;
            break;
        }
    };
    // By default transitions come first, so a new blend gets this frame's time.
    const bool advance_first = (machine.flags & AGES_AG_MACHINE_ADVANCE_FIRST) != 0;
    if (advance_first) advance_blends();
    const bool explicit_interrupt = (machine.flags & AGES_AG_MACHINE_EXPLICIT_INTERRUPT) != 0;
    const bool snap = first_update && !(machine.flags & AGES_AG_MACHINE_BLEND_ON_FIRST);

    const uint32_t limit = machine.max_transitions_per_frame ? machine.max_transitions_per_frame
                                                             : kDefaultMaxTransitions;
    for (uint32_t taken = 0; taken < limit; ++taken) {
        if (m.count) {
            const uint32_t running_flags = v.transitions[m.running[m.count - 1].transition].flags;
            const bool blocked = explicit_interrupt ? !(running_flags & AGES_AG_TRANSITION_INTERRUPTIBLE)
                                                    : (running_flags & AGES_AG_TRANSITION_NON_INTERRUPTIBLE) != 0;
            if (blocked) break;
        }
        const ages_ag_state& from = v.states[machine.first_state + m.active];
        uint32_t chain[kMaxConduitChain], chain_count = 0, target = 0;
        if (!find_exit(u, machine, m.active, from.output_node, m.time_in_state, 0, chain, &chain_count,
                       &target) ||
            target == m.active)
            break;
        const ages_ag_transition& t = v.transitions[chain[0]];
        for (uint32_t i = 0; i < chain_count; ++i) consume_triggers(u, v.transitions[chain[i]]);
        u.events->push(u.in.graph, from.name_id, AGES_AG_EVENT_STATE_LEFT, AGES_ANIM_EVENT_INSTANT, 0.0f, 1.0f, 0);
        if (t.event_name_id)
            u.events->push(u.in.graph, t.event_name_id, AGES_AG_EVENT_TRANSITION, AGES_ANIM_EVENT_INSTANT,
                           0.0f, 1.0f, 0);

        if (snap) {
            // First update: switch at once, no blend and no inertialization request.
            m.count = 0;
            memset(m.running, 0, sizeof m.running);
        } else if (t.flags & AGES_AG_TRANSITION_INERTIALIZE) {
            m.count = 0;
            memset(m.running, 0, sizeof m.running);
            // The host takes one request per frame: the shortest wins.
            if (u.inertialize && t.duration > 0.0f &&
                (!(u.inertialize->duration > 0.0f) || t.duration < u.inertialize->duration)) {
                u.inertialize->duration = t.duration;
                u.inertialize->blend_profile = u.g.transition_assets[chain[0]];
            }
        } else if (t.duration > 0.0f) {
            if (m.count == AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS) {
                memmove(m.running, m.running + 1, (m.count - 1) * sizeof m.running[0]);
                --m.count;
            }
            ActiveTransition& r = m.running[m.count++];
            r.from = m.active;
            r.to = target;
            r.transition = chain[0];
            r.elapsed = 0.0f;
            r.duration = t.duration;
            r.ease = t.ease;
            r.profile = u.g.transition_assets[chain[0]];
        } else {
            m.count = 0;
            memset(m.running, 0, sizeof m.running);
        }
        m.active = target;
        m.time_in_state = 0.0f;
        enter_state(u, machine, target);
    }
    if (!advance_first) advance_blends();
}

}  // namespace animgraph
}  // namespace ages
