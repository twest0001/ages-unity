// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "graph_blob.hpp"

#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/math.hpp"

namespace ages {
namespace animgraph {
namespace {

using anim::finitef;

constexpr uint32_t kSections = 10;
constexpr uint32_t kMaxInputs = AGES_ANIMGRAPH_MAX_NODES * AGES_ANIMGRAPH_MAX_NODE_INPUTS;
constexpr uint32_t kMaxStatesTotal = AGES_ANIMGRAPH_MAX_MACHINES * AGES_ANIMGRAPH_MAX_STATES;
constexpr uint32_t kMaxBoneFilters = 4096;
constexpr uint32_t kMaxPool = 65536;  // ints, floats

// Follows the ages_asset_header. Section order: params, nodes, inputs, machines,
// states, transitions, conditions, bone filters, ints, floats.
struct GraphHeader {
    uint64_t skeleton_hash;
    uint32_t bone_count;
    uint32_t counts[kSections];
    uint32_t offsets[kSections];
    uint32_t _pad0;
};
static_assert(sizeof(GraphHeader) == 96, "AGRF header");

const uint32_t kMaxCounts[kSections] = {
    AGES_ANIMGRAPH_MAX_PARAMS,     AGES_ANIMGRAPH_MAX_NODES,       kMaxInputs,
    AGES_ANIMGRAPH_MAX_MACHINES,   kMaxStatesTotal,                AGES_ANIMGRAPH_MAX_TRANSITIONS,
    AGES_ANIMGRAPH_MAX_CONDITIONS, kMaxBoneFilters,                kMaxPool,
    kMaxPool};

bool range_ok(uint32_t first, uint32_t count, uint32_t total)
{
    return first <= total && count <= total - first;
}

void input_limits(int32_t kind, uint32_t* min, uint32_t* max)
{
    switch (kind) {
    case AGES_AG_NODE_BLEND:
    case AGES_AG_NODE_ADDITIVE:
    case AGES_AG_NODE_MAKE_ADDITIVE: *min = *max = 2; break;
    case AGES_AG_NODE_BLEND_MULTI:
    case AGES_AG_NODE_BLEND_LIST: *min = 1; *max = AGES_ANIMGRAPH_MAX_NODE_INPUTS; break;
    case AGES_AG_NODE_LAYERED: *min = 2; *max = AGES_ANIMGRAPH_MAX_NODE_INPUTS; break;
    case AGES_AG_NODE_OUTPUT:
    case AGES_AG_NODE_SLOT:
    case AGES_AG_NODE_BONE_MODIFY:
    case AGES_AG_NODE_TWO_BONE_IK:
    case AGES_AG_NODE_LOOK_AT: *min = *max = 1; break;
    default: *min = *max = 0; break;
    }
}

// The int or float pool entries a node of this kind uses.
void check_node_pools(const GraphView& v, uint32_t i, Diagnostics& d)
{
    const ages_ag_node& n = v.nodes[i];
    uint32_t ints = 0, floats = 0;
    switch (n.kind) {
    case AGES_AG_NODE_BLEND_MULTI: ints = n.input_count; break;
    case AGES_AG_NODE_LAYERED: ints = n.input_count > 0 ? n.input_count - 1 : 0; break;
    case AGES_AG_NODE_BLEND_LIST: floats = n.input_count; break;
    case AGES_AG_NODE_BONE_MODIFY: ints = 1; break;
    case AGES_AG_NODE_TWO_BONE_IK: ints = 1; floats = 3; break;
    case AGES_AG_NODE_LOOK_AT: ints = 1; floats = 4; break;
    default: return;
    }
    if ((ints && !range_ok(n.extra_first, ints, v.int_count)) ||
        (floats && !range_ok(n.extra_first, floats, v.float_count))) {
        d.node_error(i, "extra range is outside the int or float pool");
        return;
    }
    if (n.kind == AGES_AG_NODE_BLEND_MULTI || n.kind == AGES_AG_NODE_LAYERED) {
        for (uint32_t k = 0; k < ints; ++k) {
            const int32_t p = v.ints[n.extra_first + k];
            if (p != -1 && (p < 0 || uint32_t(p) >= v.param_count))
                d.node_error(i, "weight parameter index is out of range");
        }
    } else {
        for (uint32_t k = 0; k < ints; ++k) {
            const int32_t bone = v.ints[n.extra_first + k];
            if (bone < 0 || uint32_t(bone) >= v.bone_count) d.node_error(i, "bone index is out of range");
        }
    }
    for (uint32_t k = 0; k < floats; ++k) {
        const float f = v.floats[n.extra_first + k];
        if (!finitef(f) || (n.kind == AGES_AG_NODE_BLEND_LIST && f < 0.0f))
            d.node_error(i, "float pool value is not finite, or a blend time is negative");
    }
}

void check_nodes(const GraphView& v, Diagnostics& d)
{
    uint32_t external = 0;
    uint32_t external_names[AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS] = {};
    for (uint32_t i = 0; i < v.node_count; ++i) {
        const ages_ag_node& n = v.nodes[i];
        if (n.kind < AGES_AG_NODE_OUTPUT || n.kind > AGES_AG_NODE_LOOK_AT) {
            d.node_error(i, "unknown node kind");
            continue;
        }
        if ((n.kind == AGES_AG_NODE_OUTPUT) != (i + 1 == v.node_count))
            d.node_error(i, "the last node, and only it, must be the output");
        uint32_t min = 0, max = 0;
        input_limits(n.kind, &min, &max);
        if (n.input_count < min || n.input_count > max ||
            !range_ok(n.first_input, n.input_count, v.input_count)) {
            d.node_error(i, "wrong number of inputs for this node");
            continue;
        }
        for (uint32_t k = 0; k < n.input_count; ++k) {
            const int32_t in = v.inputs[n.first_input + k];
            if (in < 0 || uint32_t(in) >= i) d.node_error(i, "an input must be an earlier node");
        }
        for (int k = 0; k < 4; ++k) {
            if (n.params[k] != -1 && (n.params[k] < 0 || uint32_t(n.params[k]) >= v.param_count))
                d.node_error(i, "parameter index is out of range");
            if (!finitef(n.values[k])) d.node_error(i, "constant is not finite");
        }
        if (n.sync_role > AGES_AG_SYNC_LEADER) d.node_error(i, "unknown sync role");
        if (n.kind == AGES_AG_NODE_SLOT && !n.name_id) d.node_error(i, "a slot node needs a slot name");
        if (n.kind == AGES_AG_NODE_STATE_MACHINE && n.extra_first >= v.machine_count)
            d.node_error(i, "state machine index is out of range");
        if (n.kind == AGES_AG_NODE_EXTERNAL_POSE) {
            bool duplicate = !n.name_id;
            for (uint32_t k = 0; k < external; ++k) duplicate |= external_names[k] == n.name_id;
            if (duplicate)
                d.node_error(i, "external pose inputs need distinct names");
            else if (external == AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS)
                d.node_error(i, "too many external pose inputs");
            else
                external_names[external++] = n.name_id;
        }
        check_node_pools(v, i, d);
    }
}

void check_conditions(const GraphView& v, const ages_ag_transition& t, int32_t machine, int32_t state,
                      int32_t transition, Diagnostics& d)
{
    uint32_t group = 0;
    for (uint32_t k = 0; k < t.condition_count; ++k) {
        const ages_ag_condition& c = v.conditions[t.first_condition + k];
        const char* problem = nullptr;
        if (c.kind < AGES_AG_COND_PARAM || c.kind > AGES_AG_COND_CURVE)
            problem = "unknown condition kind";
        else if (c.op < AGES_AG_OP_EQ || c.op > AGES_AG_OP_GE)
            problem = "unknown comparison";
        else if (!finitef(c.value))
            problem = "condition value is not finite";
        else if (c.kind == AGES_AG_COND_PARAM && (c.param < 0 || uint32_t(c.param) >= v.param_count))
            problem = "condition parameter is out of range";
        else if ((c.kind == AGES_AG_COND_SLOT_ACTIVE || c.kind == AGES_AG_COND_CURVE) && !c.name_id)
            problem = "condition needs a slot or curve name";
        else if (k > 0 && c.group < group)
            problem = "conditions must be sorted by group";
        group = c.group;
        if (problem) d.add(AGES_AG_DIAG_ERROR, -1, machine, state, transition, problem);
    }
}

void check_state(const GraphView& v, uint32_t m, uint32_t s, int32_t machine_node, Diagnostics& d)
{
    const ages_ag_machine& machine = v.machines[m];
    const ages_ag_state& state = v.states[machine.first_state + s];
    const bool conduit = (state.flags & AGES_AG_STATE_CONDUIT) != 0;
    if (conduit ? state.output_node != -1
                : (state.output_node < 0 || (machine_node >= 0 && state.output_node >= machine_node)))
        d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), int32_t(s), -1,
              conduit ? "a conduit has no output node" : "a state's node must come before the state machine");
    if (!range_ok(state.first_transition, state.transition_count, v.transition_count)) {
        d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), int32_t(s), -1, "transition range is out of bounds");
        return;
    }
    for (uint32_t k = 0; k < state.transition_count; ++k) {
        const uint32_t index = state.first_transition + k;
        const ages_ag_transition& t = v.transitions[index];
        const char* problem = nullptr;
        if (t.to_state >= machine.state_count)
            problem = "transition target is not a state of this machine";
        else if (!(t.duration >= 0.0f) || !finitef(t.duration))
            problem = "blend duration must be zero or more";
        else if (t.ease < AGES_EASE_LINEAR || t.ease > AGES_EASE_EXP_IN_OUT)
            problem = "unknown blend curve";
        else if (!range_ok(t.first_condition, t.condition_count, v.condition_count))
            problem = "condition range is out of bounds";
        else if (t.condition_count == 0 && !(t.flags & AGES_AG_TRANSITION_AUTOMATIC))
            problem = "a transition needs a condition or the automatic flag";
        else if (conduit && (t.flags & AGES_AG_TRANSITION_AUTOMATIC))
            problem = "a conduit has no clip, so its exits cannot be automatic";
        if (problem)
            d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), int32_t(s), int32_t(index), problem);
        else
            check_conditions(v, t, int32_t(m), int32_t(s), int32_t(index), d);
    }
}

void check_machines(const GraphView& v, Diagnostics& d)
{
    for (uint32_t m = 0; m < v.machine_count; ++m) {
        const ages_ag_machine& machine = v.machines[m];
        int32_t node = -1;
        for (uint32_t i = 0; i < v.node_count; ++i) {
            if (v.nodes[i].kind != AGES_AG_NODE_STATE_MACHINE || v.nodes[i].extra_first != m) continue;
            if (node >= 0) d.node_error(i, "a state machine may be used by one node only");
            if (node < 0) node = int32_t(i);
        }
        if (node < 0) d.add(AGES_AG_DIAG_WARNING, -1, int32_t(m), -1, -1, "state machine is not used");
        if (machine.state_count == 0 || machine.state_count > AGES_ANIMGRAPH_MAX_STATES ||
            !range_ok(machine.first_state, machine.state_count, v.state_count)) {
            d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), -1, -1, "state range is empty or out of bounds");
            continue;
        }
        for (uint32_t other = 0; other < m; ++other) {
            const ages_ag_machine& o = v.machines[other];
            if (uint64_t(machine.first_state) < uint64_t(o.first_state) + o.state_count &&
                uint64_t(o.first_state) < uint64_t(machine.first_state) + machine.state_count)
                d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), -1, -1, "two state machines share states");
        }
        if (machine.entry_state >= machine.state_count ||
            (v.states[machine.first_state + machine.entry_state].flags & AGES_AG_STATE_CONDUIT))
            d.add(AGES_AG_DIAG_ERROR, -1, int32_t(m), -1, -1, "the entry must be a state of this machine");
        for (uint32_t s = 0; s < machine.state_count; ++s) check_state(v, m, s, node, d);
    }
}

}  // namespace

void Diagnostics::add(int32_t severity, int32_t node, int32_t machine, int32_t state, int32_t transition,
                      const char* message)
{
    if (out && count < capacity) {
        ages_ag_diagnostic& e = out[count];
        memset(&e, 0, sizeof e);
        e.severity = severity;
        e.node = node;
        e.machine = machine;
        e.state = state;
        e.transition = transition;
        for (uint32_t i = 0; i + 1 < sizeof e.message && message[i]; ++i) e.message[i] = message[i];
    }
    ++count;
    if (severity == AGES_AG_DIAG_ERROR) ++errors;
}

uint32_t node_asset_kind(int32_t node_kind, bool* optional)
{
    *optional = false;
    switch (node_kind) {
    case AGES_AG_NODE_CLIP: return AGES_ASSET_CLIP;
    case AGES_AG_NODE_BLEND_SPACE: return AGES_ASSET_BLEND_SPACE;
    case AGES_AG_NODE_BLEND_LIST: *optional = true; return AGES_ASSET_BLEND_PROFILE;
    default: return 0;
    }
}

void graph_validate(const GraphView& v, Diagnostics& d)
{
    const uint32_t counts[kSections] = {v.param_count,      v.node_count,       v.input_count, v.machine_count,
                                        v.state_count,      v.transition_count, v.condition_count,
                                        v.bone_filter_count, v.int_count,       v.float_count};
    const void* arrays[kSections] = {v.params,      v.nodes,      v.inputs,       v.machines, v.states,
                                     v.transitions, v.conditions, v.bone_filters, v.ints,     v.floats};
    for (uint32_t s = 0; s < kSections; ++s) {
        if (counts[s] > kMaxCounts[s] || (counts[s] && !arrays[s])) {
            d.graph_error("a count is over its limit or its array is null");
            return;
        }
    }
    if (v.node_count == 0) {
        d.graph_error("a graph needs an output node");
        return;
    }
    for (uint32_t i = 0; i < v.param_count; ++i) {
        const ages_ag_param& p = v.params[i];
        if (!p.name_id || p.type < AGES_AG_PARAM_FLOAT || p.type > AGES_AG_PARAM_TRIGGER ||
            !finitef(p.default_value))
            d.graph_error("a parameter has no name, an unknown type or a bad default");
        for (uint32_t k = 0; k < i; ++k)
            if (v.params[k].name_id == p.name_id) d.graph_error("two parameters have the same name");
    }
    check_nodes(v, d);
    check_machines(v, d);
    for (uint32_t i = 0; i < v.bone_filter_count; ++i) {
        const ages_ag_bone_filter& f = v.bone_filters[i];
        if (f.node >= v.node_count || v.nodes[f.node].kind != AGES_AG_NODE_LAYERED ||
            uint64_t(f.layer) + 1 >= v.nodes[f.node].input_count || f.bone < 0 ||
            uint32_t(f.bone) >= v.bone_count)
            d.graph_error("a bone filter names no layer of a layered node, or no bone");
    }
}

ages_result graph_open(const void* blob, uint64_t size, GraphView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = GraphView();
    const ages_result checked = anim::asset_check(blob, size, AGES_ASSET_ANIM_GRAPH, AGES_ANIMGRAPH_BLOB_VERSION);
    if (checked < 0) return checked;
    const GraphHeader* h = anim::asset_array<GraphHeader>(blob, size, sizeof(ages_asset_header), 1);
    if (!h || h->bone_count == 0 || h->bone_count > AGES_ANIM_MAX_BONES) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t s = 0; s < kSections; ++s)
        if (h->counts[s] > kMaxCounts[s]) return AGES_ERR_CORRUPT_DATA;

    GraphView v = GraphView();
    v.skeleton_hash = h->skeleton_hash;
    v.bone_count = h->bone_count;
    v.param_count = h->counts[0];
    v.node_count = h->counts[1];
    v.input_count = h->counts[2];
    v.machine_count = h->counts[3];
    v.state_count = h->counts[4];
    v.transition_count = h->counts[5];
    v.condition_count = h->counts[6];
    v.bone_filter_count = h->counts[7];
    v.int_count = h->counts[8];
    v.float_count = h->counts[9];
    v.params = anim::asset_array<ages_ag_param>(blob, size, h->offsets[0], v.param_count);
    v.nodes = anim::asset_array<ages_ag_node>(blob, size, h->offsets[1], v.node_count);
    v.inputs = anim::asset_array<int32_t>(blob, size, h->offsets[2], v.input_count);
    v.machines = anim::asset_array<ages_ag_machine>(blob, size, h->offsets[3], v.machine_count);
    v.states = anim::asset_array<ages_ag_state>(blob, size, h->offsets[4], v.state_count);
    v.transitions = anim::asset_array<ages_ag_transition>(blob, size, h->offsets[5], v.transition_count);
    v.conditions = anim::asset_array<ages_ag_condition>(blob, size, h->offsets[6], v.condition_count);
    v.bone_filters = anim::asset_array<ages_ag_bone_filter>(blob, size, h->offsets[7], v.bone_filter_count);
    v.ints = anim::asset_array<int32_t>(blob, size, h->offsets[8], v.int_count);
    v.floats = anim::asset_array<float>(blob, size, h->offsets[9], v.float_count);
    if (!v.params || !v.nodes || !v.inputs || !v.machines || !v.states || !v.transitions ||
        !v.conditions || !v.bone_filters || !v.ints || !v.floats)
        return AGES_ERR_CORRUPT_DATA;
    *out = v;
    return AGES_OK;
}

ages_result graph_encode(Host host, const GraphView& v, const ages_writer* out)
{
    anim::AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(GraphHeader));
    GraphHeader h = {};
    h.skeleton_hash = v.skeleton_hash;
    h.bone_count = v.bone_count;
    h.counts[0] = v.param_count;
    h.counts[1] = v.node_count;
    h.counts[2] = v.input_count;
    h.counts[3] = v.machine_count;
    h.counts[4] = v.state_count;
    h.counts[5] = v.transition_count;
    h.counts[6] = v.condition_count;
    h.counts[7] = v.bone_filter_count;
    h.counts[8] = v.int_count;
    h.counts[9] = v.float_count;
    h.offsets[0] = b.append_array(v.params, v.param_count);
    h.offsets[1] = b.append_array(v.nodes, v.node_count);
    h.offsets[2] = b.append_array(v.inputs, v.input_count);
    h.offsets[3] = b.append_array(v.machines, v.machine_count);
    h.offsets[4] = b.append_array(v.states, v.state_count);
    h.offsets[5] = b.append_array(v.transitions, v.transition_count);
    h.offsets[6] = b.append_array(v.conditions, v.condition_count);
    h.offsets[7] = b.append_array(v.bone_filters, v.bone_filter_count);
    h.offsets[8] = b.append_array(v.ints, v.int_count);
    h.offsets[9] = b.append_array(v.floats, v.float_count);
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_ANIM_GRAPH, AGES_ANIMGRAPH_BLOB_VERSION, out);
}

}  // namespace animgraph
}  // namespace ages
