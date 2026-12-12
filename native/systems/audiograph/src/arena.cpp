// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Arena layout, initialisation, reset and migration (DESIGN sections 4.3 and 6.6).
#include <string.h>

#include "ages/core/array.hpp"
#include "ages/core/hash_map.hpp"
#include "epic/graph/variable_ops.hpp"
#include "src/instance.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

uint64_t align_up(uint64_t v, uint64_t a) { return (v + (a - 1)) & ~(a - 1); }

uint64_t node_seed(uint64_t seed, uint64_t uid)
{
    uint64_t z = seed + uid * 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

void init_slot(const Plan& plan, uint32_t i, uint8_t* at, uint32_t capacity, int32_t block_frames)
{
    const PlanSlot& s = plan.slots[i];
    slot_init(at, s.type, capacity, block_frames, s.bits, s.elements, s.count, s.string_length);
}

OpCreate create_args(Arena& a, uint32_t n)
{
    const PlanNode& node = a.plan->nodes[n];
    OpCreate c = {};
    c.settings = &a.settings;
    c.inputs = a.in_ptrs + node.first_input;
    c.config = LiteralView{AGES_AG_TYPE_NONE, 0, 0, nullptr};
    if (node.config_literal != AGES_AG_NONE) {
        const ages_ag_literal_def& l = a.plan->view.literals[node.config_literal];
        const bool array = type_is_array(l.type);
        c.config = LiteralView{l.type, l.count, array ? 0 : l.bits,
                               array ? a.plan->view.literal_data + l.bits : nullptr};
    }
    c.seed = node_seed(a.core->seed, node.uid);
    c.node_uid = node.uid;
    c.runtime = &a.node_rt[n];
    c.bound_inputs = node.bound_inputs;
    return c;
}

// Lays out the regions: with base null it only measures.
struct Layout {
    uint8_t* base = nullptr;
    uint64_t used = 0;
    template <class T>
    T* take(uint64_t count, uint64_t align = alignof(T))
    {
        used = align_up(used, align < 8 ? 8 : align);
        T* p = base ? reinterpret_cast<T*>(base + used) : nullptr;
        used += count * sizeof(T);
        return p;
    }
};

struct Sizes {
    uint32_t slots, inputs, outputs, nodes, graph_inputs, graph_outputs, ring, channels;
    uint32_t old_inputs, old_outputs;
    uint64_t slot_total, state_total, holds_total;
};

// Every table and region of an arena; the same sequence measures and assigns.
void carve(Layout& l, Arena& a, const Sizes& z, uint8_t** slot_region, uint8_t** state_region, uint64_t** holds)
{
    l.take<Arena>(1, 64);
    a.core = l.take<CoreState>(1);
    a.slot_ptr = l.take<uint8_t*>(z.slots);
    a.slot_bytes = l.take<uint64_t>(z.slots);
    a.slot_capacity = l.take<uint32_t>(z.slots);
    a.in_ptrs = l.take<const void*>(z.inputs);
    a.out_ptrs = l.take<void*>(z.outputs);
    a.node_rt = l.take<NodeRuntime>(z.nodes);
    a.state_ptr = l.take<uint8_t*>(z.nodes);
    a.state_bytes = l.take<uint64_t>(z.nodes);
    a.fade = l.take<uint8_t>(z.nodes);
    a.watch_last = l.take<uint64_t>(z.graph_outputs);
    a.watch_has = l.take<uint8_t>(z.graph_outputs);
    a.node_from = l.take<uint32_t>(z.nodes);
    a.input_from = l.take<uint32_t>(z.graph_inputs);
    a.input_to = l.take<uint32_t>(z.old_inputs);
    a.output_to = l.take<uint32_t>(z.old_outputs);
    *slot_region = l.take<uint8_t>(z.slot_total, 64);
    *state_region = l.take<uint8_t>(z.state_total, 64);
    *holds = l.take<uint64_t>(z.holds_total);
    a.overflow = l.take<float>((uint64_t)a.settings.block_frames * z.channels, 16);
    a.events = l.take<ages_ag_event>(kBlockEvents);
    a.pending = l.take<Command>(z.ring);
    a.ring = l.take<Command>(z.ring);
}

uint64_t slot_footprint(const Plan& plan, uint32_t i, int32_t block_frames)
{
    const PlanSlot& s = plan.slots[i];
    return align_up(slot_size(s.type, s.capacity, block_frames), kSlotAlign);
}

} // namespace

ages_result arena_create(const Host& host, Plan* plan, BufferRegistry& buffers, uint32_t sample_rate,
                         uint32_t block_frames, uint32_t command_capacity, uint64_t seed, const Plan* replaces,
                         Arena** out)
{
    Arena head = {};
    head.plan = plan;
    head.capacity = command_capacity;
    head.settings.sample_rate = (int32_t)sample_rate;
    head.settings.block_frames = (int32_t)block_frames;
    head.settings.block_rate = (float)sample_rate / (float)block_frames;

    Sizes z = {};
    z.slots = plan->slots.size();
    z.inputs = plan->input_slots.size();
    z.outputs = plan->output_slots.size();
    z.nodes = plan->nodes.size();
    z.graph_inputs = plan->view.header->input_count;
    z.graph_outputs = plan->view.header->output_count;
    z.channels = plan->channels;
    // The migration record is sized from the plan this arena takes over from.
    z.old_inputs = replaces ? replaces->view.header->input_count : 0;
    z.old_outputs = replaces ? replaces->view.header->output_count : 0;
    z.ring = 1;
    while (z.ring < command_capacity) z.ring *= 2;
    head.ring_size = z.ring;
    for (uint32_t i = 0; i < z.slots; ++i) z.slot_total += slot_footprint(*plan, i, (int32_t)block_frames);
    for (uint32_t n = 0; n < z.nodes; ++n) z.holds_total += plan->nodes[n].holds;

    // State sizes depend on constructor values, so build the slots once in
    // temporary memory and ask every op.
    Array<uint64_t> state_bytes(host, AGES_MEM_TEMP);
    if (!state_bytes.resize(z.nodes)) return AGES_ERR_OUT_OF_MEMORY;
    {
        uint8_t* temp = static_cast<uint8_t*>(host.alloc_bytes(z.slot_total ? z.slot_total : 1, 16, AGES_MEM_TEMP));
        Array<const void*> in_ptrs(host, AGES_MEM_TEMP);
        Array<uint8_t*> slots(host, AGES_MEM_TEMP);
        Array<NodeRuntime> rts(host, AGES_MEM_TEMP);
        if (!temp || !in_ptrs.resize(z.inputs) || !slots.resize(z.slots) || !rts.resize(z.nodes)) {
            host.free(temp);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memset(temp, 0, (size_t)(z.slot_total ? z.slot_total : 1));
        uint64_t at = 0;
        for (uint32_t i = 0; i < z.slots; ++i) {
            slots[i] = temp + at;
            init_slot(*plan, i, slots[i], plan->slots[i].capacity, (int32_t)block_frames);
            at += slot_footprint(*plan, i, (int32_t)block_frames);
        }
        for (uint32_t i = 0; i < z.inputs; ++i) in_ptrs[i] = slots[plan->input_slots[i]];
        CoreState core = {};
        core.seed = seed;
        Arena probe = head;
        probe.core = &core;
        probe.in_ptrs = in_ptrs.data();
        probe.node_rt = rts.data();
        for (uint32_t n = 0; n < z.nodes; ++n) {
            rts[n] = NodeRuntime{&buffers, plan->view.strings, plan->view.header->string_bytes, 0, nullptr};
            state_bytes[n] = plan->nodes[n].op->state_size(create_args(probe, n));
            if (state_bytes[n] > (1ull << 30)) {
                host.free(temp);
                return AGES_ERR_OUT_OF_MEMORY;
            }
            const uint64_t align = plan->nodes[n].op->state_align;
            z.state_total = align_up(z.state_total, align) + state_bytes[n];
        }
        host.free(temp);
    }

    Layout measure;
    Arena dummy = head;
    uint8_t* slot_region = nullptr;
    uint8_t* state_region = nullptr;
    uint64_t* holds = nullptr;
    carve(measure, dummy, z, &slot_region, &state_region, &holds);
    const uint64_t total = align_up(measure.used, 64);
    // The host contract stops at 16-byte alignment; op state may ask for 64.
    uint8_t* memory = static_cast<uint8_t*>(host.alloc_bytes(total + 48, 16, AGES_MEM_STATE));
    if (!memory) return AGES_ERR_OUT_OF_MEMORY;
    uint8_t* base = memory + (align_up((uint64_t)(uintptr_t)memory, 64) - (uint64_t)(uintptr_t)memory);
    memset(base, 0, (size_t)total);
    Arena* a = reinterpret_cast<Arena*>(base);
    *a = head;
    a->memory = memory;
    a->bytes = total;
    Layout l{base, 0};
    carve(l, *a, z, &slot_region, &state_region, &holds);
    plan_add_ref(plan);

    a->core->seed = seed;
    a->core->overflow_pos = (int32_t)block_frames;
    uint64_t at = 0;
    for (uint32_t i = 0; i < z.slots; ++i) {
        a->slot_ptr[i] = slot_region + at;
        a->slot_capacity[i] = plan->slots[i].capacity;
        a->slot_bytes[i] = slot_size(plan->slots[i].type, plan->slots[i].capacity, (int32_t)block_frames);
        init_slot(*plan, i, a->slot_ptr[i], a->slot_capacity[i], (int32_t)block_frames);
        at += slot_footprint(*plan, i, (int32_t)block_frames);
    }
    for (uint32_t i = 0; i < z.inputs; ++i) a->in_ptrs[i] = a->slot_ptr[plan->input_slots[i]];
    for (uint32_t i = 0; i < z.outputs; ++i)
        a->out_ptrs[i] = plan->output_slots[i] == AGES_AG_NONE ? nullptr : a->slot_ptr[plan->output_slots[i]];
    uint64_t state_at = 0, hold_at = 0;
    for (uint32_t n = 0; n < z.nodes; ++n) {
        const PlanNode& node = plan->nodes[n];
        state_at = align_up(state_at, node.op->state_align);
        a->state_ptr[n] = state_region + state_at;
        a->state_bytes[n] = state_bytes[n];
        state_at += state_bytes[n];
        a->node_rt[n] = NodeRuntime{&buffers, plan->view.strings, plan->view.header->string_bytes, node.holds,
                                    holds + hold_at};
        hold_at += node.holds;
        a->node_from[n] = AGES_AG_NONE;
    }

    for (uint32_t o = 0; o < z.nodes; ++o) {
        const uint32_t n = plan->order[o];
        const ages_result r = plan->nodes[n].op->init(create_args(*a, n), arena_context(*a, n));
        if (r < 0) {
            host.logf(AGES_LOG_ERROR, "audiograph", "%s: init failed (%d)", plan->nodes[n].op->name, r);
            arena_destroy(host, a);
            return r;
        }
    }
    *out = a;
    return AGES_OK;
}

void arena_destroy(const Host& host, Arena* a)
{
    if (!a) return;
    for (uint32_t n = 0; n < a->plan->nodes.size(); ++n) node_release_holds(a->node_rt[n]);
    plan_release(a->plan);
    host.free(a->memory);
}

OpContext arena_context(Arena& a, uint32_t n)
{
    const PlanNode& node = a.plan->nodes[n];
    return OpContext{a.state_ptr[n], a.in_ptrs + node.first_input, a.out_ptrs + node.first_output, &a.settings,
                     a.core->block_start, &a.node_rt[n], node.bound_inputs};
}

Arena* arena_switch(InstanceSlot& slot, Arena* a)
{
    for (;;) {
        Arena* next = __atomic_load_n(&a->next, __ATOMIC_ACQUIRE);
        if (!next) return a;
        arena_migrate(*next, *a);
        __atomic_store_n(&a->retired, 1u, __ATOMIC_RELEASE);
        a = next;
        __atomic_store_n(&slot.active, a, __ATOMIC_RELEASE);
    }
}

void arena_quiet_constants(Arena& a, uint32_t n)
{
    const Plan& plan = *a.plan;
    const PlanNode& node = plan.nodes[n];
    for (uint32_t k = 0; k < node.op->input_count; ++k) {
        const uint32_t s = plan.input_slots[node.first_input + k];
        const PlanSlot& slot = plan.slots[s];
        if (slot.type == AGES_AG_TYPE_TRIGGER && (slot.kind == kSlotLiteral || slot.kind == kSlotDefault))
            reinterpret_cast<Trigger*>(a.slot_ptr[s])->reset();
    }
}

void arena_add_event(Arena& a, int32_t kind, uint32_t index, uint32_t frame, int32_t type, uint64_t bits)
{
    uint32_t at = a.core->event_count;
    if (at >= kBlockEvents) return;
    for (; at > 0 && a.events[at - 1].frame > frame; --at) a.events[at] = a.events[at - 1];
    a.events[at] = ages_ag_event{kind, index, frame, type, bits};
    ++a.core->event_count;
}

bool arena_add_pending(Arena& a, const Command& c)
{
    uint32_t at = a.core->pending_count;
    if (at >= a.ring_size) {
        ++a.core->dropped;
        return false;
    }
    for (; at > 0 && a.pending[at - 1].at_frame > c.at_frame; --at) a.pending[at] = a.pending[at - 1];
    a.pending[at] = c;
    ++a.core->pending_count;
    return true;
}

void arena_drain_ring(Arena& a)
{
    uint32_t head = __atomic_load_n(&a.ring_head, __ATOMIC_RELAXED);
    const uint32_t tail = __atomic_load_n(&a.ring_tail, __ATOMIC_ACQUIRE);
    // A full pending list leaves the rest in the ring: the host sees a full queue.
    while (head != tail && a.core->pending_count < a.ring_size) {
        arena_add_pending(a, a.ring[head & (a.ring_size - 1)]);
        ++head;
    }
    __atomic_store_n(&a.ring_head, head, __ATOMIC_RELEASE);
}

void arena_reset(Arena& a, bool play)
{
    const Plan& plan = *a.plan;
    for (uint32_t o = 0; o < plan.order.size(); ++o) {
        const uint32_t n = plan.order[o];
        if (plan.nodes[n].op->reset) plan.nodes[n].op->reset(arena_context(a, n));
    }
    for (uint32_t i = 0; i < plan.slots.size(); ++i) {
        const PlanSlot& s = plan.slots[i];
        if (s.kind == kSlotLiteral || s.kind == kSlotDefault || s.kind == kSlotDelayed)
            init_slot(plan, i, a.slot_ptr[i], a.slot_capacity[i], a.settings.block_frames);
        else if (s.kind == kSlotInput && s.type == AGES_AG_TYPE_TRIGGER)
            reinterpret_cast<Trigger*>(a.slot_ptr[i])->reset(); // inputs keep values, not events
    }
    if (play && plan.play_input != AGES_AG_NONE)
        reinterpret_cast<Trigger*>(a.slot_ptr[plan.graph_input_slots[plan.play_input]])->trigger_frame(0);
}

void arena_map(Arena& to, const Arena& from)
{
    const Plan& p = *to.plan;
    const Plan& q = *from.plan;
    HashMap64 map(p.host);
    // Nodes by uid (the audio thread must not search).
    bool ok = true;
    for (uint32_t n = 0; n < q.nodes.size(); ++n) ok = ok && map.set(q.nodes[n].uid, n);
    for (uint32_t n = 0; n < p.nodes.size(); ++n) {
        uint32_t f = AGES_AG_NONE;
        if (ok && map.find(p.nodes[n].uid, &f) && q.nodes[f].kind_id != p.nodes[n].kind_id) f = AGES_AG_NONE;
        to.node_from[n] = f;
    }
    // Graph inputs and outputs by name id.
    map.clear();
    for (uint32_t i = 0; i < q.view.header->input_count; ++i) {
        ok = ok && map.set(q.view.inputs[i].name_id, i);
        to.input_to[i] = AGES_AG_NONE;
    }
    for (uint32_t i = 0; i < p.view.header->input_count; ++i) {
        uint32_t f = AGES_AG_NONE;
        if (ok && map.find(p.view.inputs[i].name_id, &f) && q.view.inputs[f].type != p.view.inputs[i].type)
            f = AGES_AG_NONE;
        to.input_from[i] = f;
        if (f != AGES_AG_NONE) to.input_to[f] = i;
    }
    map.clear();
    for (uint32_t i = 0; i < p.view.header->output_count; ++i) ok = ok && map.set(p.view.outputs[i].name_id, i);
    for (uint32_t i = 0; i < q.view.header->output_count; ++i) {
        uint32_t t = AGES_AG_NONE;
        if (ok) map.find(q.view.outputs[i].name_id, &t);
        to.output_to[i] = t;
    }
}

namespace {

// A slot's value into a slot of the same type; arrays are clamped to the room.
void copy_slot(Arena& to, uint32_t t, const Arena& from, uint32_t f)
{
    const int32_t type = to.plan->slots[t].type;
    if (type != from.plan->slots[f].type) return;
    if (type_is_array(type)) {
        const ArrayHeader* src = reinterpret_cast<const ArrayHeader*>(from.slot_ptr[f]);
        ArrayHeader* dst = reinterpret_cast<ArrayHeader*>(to.slot_ptr[t]);
        dst->count = src->count < dst->capacity ? src->count : dst->capacity;
        memcpy(dst->data<uint8_t>(), src->data<uint8_t>(),
               (size_t)dst->count * array_element_size(type_element(type)));
    } else if (to.slot_bytes[t] == from.slot_bytes[f]) {
        memcpy(to.slot_ptr[t], from.slot_ptr[f], (size_t)to.slot_bytes[t]);
    }
}

} // namespace

void arena_migrate(Arena& to, Arena& from)
{
    const Plan& p = *to.plan;
    const Plan& q = *from.plan;
    CoreState& c = *to.core;
    const CoreState& old = *from.core;
    const int32_t bf = to.settings.block_frames;

    arena_drain_ring(from);
    c.block_start = old.block_start;
    c.frames_rendered = old.frames_rendered;
    c.seed = old.seed;
    c.status = old.status;
    c.overflow_pos = old.overflow_pos;
    c.overflow_valid = old.overflow_valid;
    c.dropped += old.dropped;
    memcpy(c.probes, old.probes, sizeof c.probes);
    c.pending_count = 0;
    c.event_count = 0;

    // The rest of the overflow block, channel by channel.
    for (int32_t i = 0; i < bf; ++i)
        for (uint32_t ch = 0; ch < p.channels; ++ch)
            to.overflow[i * (int32_t)p.channels + (int32_t)ch] =
                ch < q.channels ? from.overflow[i * (int32_t)q.channels + (int32_t)ch] : 0.0f;
    // Events not served yet (only when migrating in the middle of a block).
    const bool unserved = old.overflow_pos < bf;
    for (uint32_t e = 0; unserved && e < old.event_count; ++e) {
        ages_ag_event ev = from.events[e];
        if (ev.kind == AGES_AG_EVENT_TRIGGER || ev.kind == AGES_AG_EVENT_VALUE) {
            ev.index = to.output_to[ev.index];
            if (ev.index == AGES_AG_NONE) continue;
        }
        arena_add_event(to, ev.kind, ev.index, ev.frame, ev.type, ev.bits);
    }

    // A watched output that did not change is not reported again.
    for (uint32_t i = 0; i < q.view.header->output_count; ++i) {
        const uint32_t t = to.output_to[i];
        if (t == AGES_AG_NONE || p.view.outputs[t].type != q.view.outputs[i].type) continue;
        to.watch_has[t] = from.watch_has[i];
        to.watch_last[t] = from.watch_last[i];
    }
    for (uint32_t i = 0; i < p.view.header->input_count; ++i)
        if (to.input_from[i] != AGES_AG_NONE)
            copy_slot(to, p.graph_input_slots[i], from, q.graph_input_slots[to.input_from[i]]);
    for (uint32_t i = 0; i < p.delayed_slots.size() && i < q.delayed_slots.size(); ++i)
        copy_slot(to, p.delayed_slots[i], from, q.delayed_slots[i]);

    for (uint32_t n = 0; n < p.nodes.size(); ++n) {
        const uint32_t f = to.node_from[n];
        const PlanNode& node = p.nodes[n];
        bool carried = false;
        if (f != AGES_AG_NONE) {
            const PlanNode& prev = q.nodes[f];
            if (from.state_bytes[f] == to.state_bytes[n]) {
                if (to.state_bytes[n]) memcpy(to.state_ptr[n], from.state_ptr[f], (size_t)to.state_bytes[n]);
                carried = true;
            }
            if (carried) {
                // The buffers the state holds move with it.
                node_release_holds(to.node_rt[n]);
                for (uint32_t h = 0; h < from.node_rt[f].hold_capacity && h < to.node_rt[n].hold_capacity; ++h) {
                    to.node_rt[n].holds[h] = from.node_rt[f].holds[h];
                    from.node_rt[f].holds[h] = 0;
                }
                if (node.var_role == kVarNone)
                    for (uint32_t k = 0; k < node.op->output_count; ++k)
                        copy_slot(to, p.output_slots[node.first_output + k], from,
                                  q.output_slots[prev.first_output + k]);
            }
        }
        // A fresh node reports NODE_RESET and fades in when it first runs.
        to.fade[n] = carried ? from.fade[f] : 1;
        if (carried && old.block_start > 0) arena_quiet_constants(to, n);
    }

    // Commands not yet applied, re-aimed at the new graph's inputs.
    const auto carry = [&](Command cmd) {
        if (cmd.kind == AGES_AG_CMD_SET || cmd.kind == AGES_AG_CMD_TRIGGER) {
            cmd.index = to.input_to[cmd.index];
            if (cmd.index == AGES_AG_NONE) {
                ++c.dropped;
                return;
            }
        }
        arena_add_pending(to, cmd);
    };
    for (uint32_t i = 0; i < old.pending_count; ++i) carry(from.pending[i]);
    uint32_t head = __atomic_load_n(&from.ring_head, __ATOMIC_RELAXED);
    const uint32_t tail = __atomic_load_n(&from.ring_tail, __ATOMIC_ACQUIRE);
    for (; head != tail; ++head) carry(from.ring[head & (from.ring_size - 1)]);
    __atomic_store_n(&from.ring_head, head, __ATOMIC_RELEASE);
}

} // namespace ag
} // namespace ages
