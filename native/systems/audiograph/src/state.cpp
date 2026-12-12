// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// state_save / state_load, schema 1 (DESIGN section 8.2).
//
//   AGCX  instance count, the handle pool
//   AGIN  one per instance, in handle-id order: the desc, the clock, graph vertices,
//         audio not yet served, queued commands, then one record per node
//
// A node record's state leaves out the ranges its op names as not needed
// (OpDesc::state_holes: scratch, unreachable history); loading zeroes them.
//
// Loading into the same graph restores every byte. A changed graph is matched the
// way a live update matches it: inputs and outputs by name, nodes by uid. Graphs
// and buffers are the host's: they must be registered again before state_load.
// The blob is checked for structure; op state bytes are taken as they are.
#include <string.h>

#include "epic/graph/variable_ops.hpp"
#include "src/api.hpp"
#include "src/slots.hpp"

#ifdef AGES_AG_TEST_STATE_SCHEMA  // test-only image, see plugin.cpp
#define AG_STATE_SCHEMA AGES_AG_TEST_STATE_SCHEMA
#else
#define AG_STATE_SCHEMA AGES_AG_STATE_SCHEMA
#endif

namespace ages {
namespace ag {
namespace {

constexpr uint32_t kTagContext = AGES_FOURCC('A', 'G', 'C', 'X');
constexpr uint32_t kTagInstance = AGES_FOURCC('A', 'G', 'I', 'N');
constexpr uint32_t kContextChunkVersion = 1;
constexpr uint32_t kInstanceChunkVersion = 2; // 1 had no holes, and the same layout otherwise
constexpr uint64_t kMaxNodeStateBytes = 1ull << 28;

// The fixed part of an instance record (no padding).
struct InstanceRecord {
    uint64_t id;
    uint64_t graph_id;
    uint64_t content_hash;
    uint64_t user;
    uint64_t desc_seed;
    uint32_t sample_rate;
    uint32_t block_frames;
    float block_rate;
    uint32_t command_capacity;
    uint32_t flags;
    int32_t status;
    uint64_t frames_rendered;
};

struct NodeRecord {
    uint64_t uid;
    uint32_t kind_id;
    uint32_t state_version;
    uint64_t state_bytes;
    uint32_t hold_count;
    uint32_t output_count; // outputs saved (0 for a variable op)
    uint32_t fade;
    uint32_t hole_count; // StateHole entries, before the state bytes
};

struct SlotRecord {
    uint32_t key; // name id, or index
    int32_t type;
    uint64_t bytes;
};

// ---- save --------------------------------------------------------------------------

// The holes of node n's state, in order, inside the block and not overlapping.
StateHoles node_holes(const Arena& a, uint32_t n)
{
    StateHoles holes;
    const OpDesc& op = *a.plan->nodes[n].op;
    if (op.state_holes && a.state_bytes[n]) op.state_holes(arena_context(const_cast<Arena&>(a), n), &holes);
    for (uint32_t i = 1; i < holes.count; ++i) {
        const StateHole h = holes.hole[i];
        uint32_t k = i;
        for (; k && holes.hole[k - 1].offset > h.offset; --k) holes.hole[k] = holes.hole[k - 1];
        holes.hole[k] = h;
    }
    uint32_t kept = 0;
    uint64_t end = 0;
    for (uint32_t i = 0; i < holes.count; ++i) {
        const StateHole h = holes.hole[i];
        if (h.offset < end || (uint64_t)h.offset + h.bytes > a.state_bytes[n]) continue; // saved instead
        end = (uint64_t)h.offset + h.bytes;
        holes.hole[kept++] = h;
    }
    holes.count = kept;
    return holes;
}

void put_state(BlobWriter& w, const uint8_t* state, uint64_t bytes, const StateHoles& holes)
{
    w.write(holes.hole, sizeof(StateHole) * (uint64_t)holes.count);
    uint64_t at = 0;
    for (uint32_t i = 0; i < holes.count; ++i) {
        w.write(state + at, holes.hole[i].offset - at);
        at = (uint64_t)holes.hole[i].offset + holes.hole[i].bytes;
    }
    w.write(state + at, bytes - at);
}

void put_slot(BlobWriter& w, const Arena& a, uint32_t s, uint32_t key)
{
    w.put(SlotRecord{key, a.plan->slots[s].type, a.slot_bytes[s]});
    w.write(a.slot_ptr[s], a.slot_bytes[s]);
}

void put_instance(BlobWriter& w, const ages_plugin_ctx& ctx, uint64_t id, const InstanceSlot& slot)
{
    const Arena& a = *slot.latest;
    const Plan& plan = *a.plan;
    const GraphView& v = plan.view;
    const CoreState& c = *a.core;

    w.put(InstanceRecord{id, ctx.graphs[slot.graph].id, v.header->content_hash, slot.desc.user, slot.desc.seed,
                         slot.desc.sample_rate, slot.desc.block_frames, slot.desc.block_rate,
                         slot.desc.command_capacity, slot.desc.flags, slot.status, slot.frames_rendered});
    w.put(c);

    w.put(v.header->input_count);
    for (uint32_t i = 0; i < v.header->input_count; ++i)
        put_slot(w, a, plan.graph_input_slots[i], v.inputs[i].name_id);

    w.put(v.header->output_count);
    for (uint32_t i = 0; i < v.header->output_count; ++i) {
        w.put(v.outputs[i].name_id);
        w.put((uint32_t)a.watch_has[i]);
        w.put(a.watch_last[i]);
    }

    w.put(plan.channels);
    w.write(a.overflow, (uint64_t)sizeof(float) * slot.desc.block_frames * plan.channels);
    w.write(a.events, (uint64_t)sizeof(ages_ag_event) * c.event_count);
    w.write(a.pending, (uint64_t)sizeof(Command) * c.pending_count);
    // Commands the audio thread has not taken from the queue yet.
    const uint32_t head = __atomic_load_n(&a.ring_head, __ATOMIC_ACQUIRE);
    const uint32_t tail = __atomic_load_n(&a.ring_tail, __ATOMIC_ACQUIRE);
    w.put(tail - head);
    for (uint32_t i = head; i != tail; ++i) w.put(a.ring[i & (a.ring_size - 1)]);

    w.put(plan.delayed_slots.size());
    for (uint32_t i = 0; i < plan.delayed_slots.size(); ++i) put_slot(w, a, plan.delayed_slots[i], i);
    w.put(plan.owned_triggers.size());
    for (uint32_t i = 0; i < plan.owned_triggers.size(); ++i) put_slot(w, a, plan.owned_triggers[i], i);

    w.put(plan.nodes.size());
    for (uint32_t n = 0; n < plan.nodes.size(); ++n) {
        const PlanNode& node = plan.nodes[n];
        const NodeRuntime& rt = a.node_rt[n];
        const uint32_t outputs = node.var_role == kVarNone ? node.op->output_count : 0;
        const StateHoles holes = node_holes(a, n);
        w.put(NodeRecord{node.uid, node.kind_id, node.op->state_version, a.state_bytes[n], rt.hold_capacity, outputs,
                         a.fade[n], holes.count});
        w.write(rt.holds, (uint64_t)sizeof(uint64_t) * rt.hold_capacity);
        put_state(w, static_cast<const uint8_t*>(a.state_ptr[n]), a.state_bytes[n], holes);
        for (uint32_t k = 0; k < outputs; ++k) put_slot(w, a, plan.output_slots[node.first_output + k], k);
    }
}

// ---- load --------------------------------------------------------------------------

// Reads one slot record into `scratch`.
ages_result get_slot(BlobReader& r, SlotRecord* record, Array<uint8_t>& scratch)
{
    if (r.get(record) < 0 || record->bytes > r.remaining()) return AGES_ERR_CORRUPT_DATA;
    return r.read_array(&scratch, (uint32_t)record->bytes);
}

// A saved value into slot `s`, if the types agree. Arrays are clamped to the room.
void restore_slot(Arena& a, uint32_t s, const SlotRecord& record, const Array<uint8_t>& data)
{
    const int32_t type = a.plan->slots[s].type;
    if (type != record.type) return;
    if (type_is_array(type)) {
        ArrayHeader saved;
        if (data.size() < sizeof saved) return;
        memcpy(&saved, data.data(), sizeof saved);
        ArrayHeader* to = reinterpret_cast<ArrayHeader*>(a.slot_ptr[s]);
        if (record.bytes == a.slot_bytes[s] && saved.capacity == to->capacity && saved.count <= saved.capacity) {
            memcpy(a.slot_ptr[s], data.data(), data.size());
            return;
        }
        const uint32_t element = array_element_size(type_element(type));
        const uint32_t held = (uint32_t)((data.size() - sizeof saved) / element);
        uint32_t count = saved.count < held ? saved.count : held;
        if (count > to->capacity) count = to->capacity;
        to->count = count;
        memcpy(to->data<uint8_t>(), data.data() + sizeof saved, (size_t)count * element);
    } else if (record.bytes == a.slot_bytes[s]) {
        memcpy(a.slot_ptr[s], data.data(), data.size());
    }
}

// The state of one node record, with its holes filled with zeros.
ages_result get_state(BlobReader& r, const NodeRecord& record, Array<uint8_t>& state)
{
    if (record.state_bytes > kMaxNodeStateBytes || record.hole_count > StateHoles::kMax) return AGES_ERR_CORRUPT_DATA;
    StateHoles holes;
    holes.count = record.hole_count;
    if (holes.count && r.read(holes.hole, sizeof(StateHole) * (uint64_t)holes.count) < 0)
        return AGES_ERR_CORRUPT_DATA;
    uint64_t end = 0, skipped = 0;
    for (uint32_t i = 0; i < holes.count; ++i) {
        const StateHole h = holes.hole[i];
        if (h.offset < end || (uint64_t)h.offset + h.bytes > record.state_bytes) return AGES_ERR_CORRUPT_DATA;
        end = (uint64_t)h.offset + h.bytes;
        skipped += h.bytes;
    }
    if (record.state_bytes - skipped > r.remaining()) return AGES_ERR_CORRUPT_DATA;
    if (!state.resize((uint32_t)record.state_bytes)) return AGES_ERR_OUT_OF_MEMORY;
    uint64_t at = 0;
    for (uint32_t i = 0; i <= holes.count; ++i) {
        const uint64_t to = i < holes.count ? holes.hole[i].offset : record.state_bytes;
        if (to > at && r.read(state.data() + at, to - at) < 0) return AGES_ERR_CORRUPT_DATA;
        if (i == holes.count) break;
        memset(state.data() + to, 0, holes.hole[i].bytes);
        at = to + holes.hole[i].bytes;
    }
    return AGES_OK;
}

// The node that takes over the saved state of `record`, or false for a fresh start.
bool restore_state(Arena& a, uint32_t n, const NodeRecord& record, const Array<uint8_t>& state)
{
    const OpDesc& op = *a.plan->nodes[n].op;
    if (record.state_version == op.state_version) {
        if (record.state_bytes != a.state_bytes[n]) return false;
        if (record.state_bytes) memcpy(a.state_ptr[n], state.data(), state.size());
        return true;
    }
    return op.migrate && op.migrate(arena_context(a, n), record.state_version, state.data(), state.size());
}

// Where each saved input and output went in the current graph.
struct Remap {
    Array<uint32_t> inputs, outputs;
    explicit Remap(const Host& host) : inputs(host, AGES_MEM_TEMP), outputs(host, AGES_MEM_TEMP) {}
};

bool keep_command(const Arena& a, const Remap& remap, Command& c)
{
    const GraphView& v = a.plan->view;
    switch (c.kind) {
    case AGES_AG_CMD_SET:
    case AGES_AG_CMD_TRIGGER: {
        c.index = c.index < remap.inputs.size() ? remap.inputs[c.index] : AGES_AG_NONE;
        if (c.index == AGES_AG_NONE) return false;
        const int32_t type = v.inputs[c.index].type;
        return c.kind == AGES_AG_CMD_TRIGGER ? type == AGES_AG_TYPE_TRIGGER
                                             : type == c.type && !type_is_array(type) &&
                                                   type != AGES_AG_TYPE_TRIGGER && type != AGES_AG_TYPE_STRING;
    }
    case AGES_AG_CMD_PROBE: return c.index < AGES_AG_MAX_PROBES;
    case AGES_AG_CMD_RESET: return true;
    default: return false;
    }
}

// Fill the fresh arena `a` from the rest of an instance record.
ages_result get_arena(BlobReader& r, ages_plugin_ctx& ctx, Arena& a, bool same_graph)
{
    const Plan& plan = *a.plan;
    const GraphView& v = plan.view;
    const uint32_t bf = (uint32_t)a.settings.block_frames;
    CoreState& c = *a.core;
    Array<uint8_t> scratch(ctx.host, AGES_MEM_TEMP);
    Remap remap(ctx.host);

    CoreState saved;
    if (r.get(&saved) < 0) return AGES_ERR_CORRUPT_DATA;
    if (saved.overflow_pos < 0 || (uint32_t)saved.overflow_pos > bf || saved.overflow_valid < 0 ||
        (uint32_t)saved.overflow_valid > bf || saved.event_count > kBlockEvents || saved.pending_count > a.ring_size)
        return AGES_ERR_CORRUPT_DATA;
    c = saved;
    c.event_count = 0;
    c.pending_count = 0;
    const bool unserved = (uint32_t)saved.overflow_pos < bf;

    uint32_t count;
    if (r.get(&count) < 0 || count > AGES_AG_MAX_GRAPH_VERTICES) return AGES_ERR_CORRUPT_DATA;
    if (!remap.inputs.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        SlotRecord record;
        ages_result res = get_slot(r, &record, scratch);
        if (res < 0) return res;
        remap.inputs[i] = AGES_AG_NONE;
        for (uint32_t k = 0; k < v.header->input_count; ++k) {
            if (v.inputs[k].name_id != record.key || v.inputs[k].type != record.type) continue;
            remap.inputs[i] = k;
            restore_slot(a, plan.graph_input_slots[k], record, scratch);
            break;
        }
    }

    if (r.get(&count) < 0 || count > AGES_AG_MAX_GRAPH_VERTICES) return AGES_ERR_CORRUPT_DATA;
    if (!remap.outputs.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t name_id, has;
        uint64_t last;
        if (r.get(&name_id) < 0 || r.get(&has) < 0 || r.get(&last) < 0) return AGES_ERR_CORRUPT_DATA;
        remap.outputs[i] = AGES_AG_NONE;
        for (uint32_t k = 0; k < v.header->output_count; ++k) {
            if (v.outputs[k].name_id != name_id) continue;
            remap.outputs[i] = k;
            a.watch_has[k] = (uint8_t)(has != 0);
            a.watch_last[k] = last;
            break;
        }
    }

    uint32_t channels;
    if (r.get(&channels) < 0 || channels > AGES_AG_MAX_CHANNELS) return AGES_ERR_CORRUPT_DATA;
    const uint64_t overflow_bytes = (uint64_t)sizeof(float) * bf * channels;
    if (overflow_bytes > r.remaining()) return AGES_ERR_CORRUPT_DATA;
    if (channels == plan.channels) {
        if (r.read(a.overflow, overflow_bytes) < 0) return AGES_ERR_CORRUPT_DATA;
    } else {
        for (uint32_t i = 0; i < bf; ++i)
            for (uint32_t ch = 0; ch < channels; ++ch) {
                float x;
                if (r.get(&x) < 0) return AGES_ERR_CORRUPT_DATA;
                if (ch < plan.channels) a.overflow[i * plan.channels + ch] = x;
            }
    }

    for (uint32_t i = 0; i < saved.event_count; ++i) {
        ages_ag_event e;
        if (r.get(&e) < 0) return AGES_ERR_CORRUPT_DATA;
        if (!unserved) continue;
        if (e.kind == AGES_AG_EVENT_TRIGGER || e.kind == AGES_AG_EVENT_VALUE) {
            e.index = e.index < remap.outputs.size() ? remap.outputs[e.index] : AGES_AG_NONE;
            if (e.index == AGES_AG_NONE) continue;
        }
        arena_add_event(a, e.kind, e.index, e.frame, e.type, e.bits);
    }
    // Served events are never read again, but their number is part of the state.
    if (!unserved) c.event_count = 0;

    for (uint32_t i = 0; i < saved.pending_count; ++i) {
        Command cmd;
        if (r.get(&cmd) < 0) return AGES_ERR_CORRUPT_DATA;
        if (keep_command(a, remap, cmd)) arena_add_pending(a, cmd);
        else ++c.dropped;
    }
    uint32_t queued;
    if (r.get(&queued) < 0 || queued > a.capacity) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < queued; ++i) {
        Command cmd;
        if (r.get(&cmd) < 0) return AGES_ERR_CORRUPT_DATA;
        if (keep_command(a, remap, cmd)) a.ring[a.ring_tail++ & (a.ring_size - 1)] = cmd;
        else ++c.dropped;
    }

    if (r.get(&count) < 0 || count > AGES_AG_MAX_GRAPH_VERTICES) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i) {
        SlotRecord record;
        const ages_result res = get_slot(r, &record, scratch);
        if (res < 0) return res;
        if (i < plan.delayed_slots.size()) restore_slot(a, plan.delayed_slots[i], record, scratch);
    }
    if (r.get(&count) < 0) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i) {
        SlotRecord record;
        const ages_result res = get_slot(r, &record, scratch);
        if (res < 0) return res;
        // Which constant is which is only known for the graph that was saved.
        if (same_graph && i < plan.owned_triggers.size()) restore_slot(a, plan.owned_triggers[i], record, scratch);
    }

    HashMap64 by_uid(ctx.host);
    for (uint32_t n = 0; n < plan.nodes.size(); ++n)
        if (!by_uid.set(plan.nodes[n].uid, n)) return AGES_ERR_OUT_OF_MEMORY;
    Array<uint8_t> restored(ctx.host, AGES_MEM_TEMP);
    if (!restored.resize(plan.nodes.size())) return AGES_ERR_OUT_OF_MEMORY;

    if (r.get(&count) < 0 || count > AGES_AG_MAX_NODES) return AGES_ERR_CORRUPT_DATA;
    Array<uint64_t> holds(ctx.host, AGES_MEM_TEMP);
    Array<uint8_t> state(ctx.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < count; ++i) {
        NodeRecord record;
        if (r.get(&record) < 0) return AGES_ERR_CORRUPT_DATA;
        ages_result res = r.read_array(&holds, record.hold_count);
        if (res >= 0) res = get_state(r, record, state);
        if (res < 0) return res;
        uint32_t n = AGES_AG_NONE;
        if (!by_uid.find(record.uid, &n) || plan.nodes[n].kind_id != record.kind_id || restored[n] ||
            !restore_state(a, n, record, state))
            n = AGES_AG_NONE;
        for (uint32_t k = 0; k < record.output_count; ++k) {
            SlotRecord out;
            res = get_slot(r, &out, scratch);
            if (res < 0) return res;
            if (n != AGES_AG_NONE && plan.nodes[n].var_role == kVarNone && out.key < plan.nodes[n].op->output_count)
                restore_slot(a, plan.output_slots[plan.nodes[n].first_output + out.key], out, scratch);
        }
        if (n == AGES_AG_NONE) continue;
        restored[n] = 1;
        a.fade[n] = (uint8_t)(record.fade != 0);
        if (!same_graph && c.block_start > 0) arena_quiet_constants(a, n);

        // Hold again what the state holds.
        NodeRuntime& rt = a.node_rt[n];
        node_release_holds(rt);
        for (uint32_t h = 0; h < record.hold_count && h < rt.hold_capacity; ++h) {
            PcmView view;
            if (!holds[h]) continue;
            if (ctx.buffers.acquire(holds[h], &view))
                rt.holds[h] = holds[h];
            else
                ctx.host.logf(AGES_LOG_WARN, "audiograph", "state_load: buffer %llu is not registered",
                              (unsigned long long)holds[h]);
        }
    }

    for (uint32_t n = 0; n < plan.nodes.size(); ++n) {
        if (restored[n]) continue;
        a.fade[n] = 1; // NODE_RESET and a fade in when it first runs
        ctx.host.logf(AGES_LOG_WARN, "audiograph", "state_load: node %llu (%s) starts fresh",
                      (unsigned long long)plan.nodes[n].uid, plan.nodes[n].op->name);
    }
    return AGES_OK;
}

// One AGIN chunk: a new arena in the slot of its saved handle. A graph that was not
// registered again loses its instances (logged).
ages_result get_instance(BlobReader& r, ages_plugin_ctx& ctx)
{
    InstanceRecord record;
    if (r.get(&record) < 0 || !ctx.handles.valid(record.id)) return AGES_ERR_CORRUPT_DATA;
    InstanceSlot& slot = ctx.instances[HandlePool::index(record.id)];
    if (slot.id) return AGES_ERR_CORRUPT_DATA;
    GraphEntry* graph = graph_lookup(ctx, record.graph_id);
    if (!graph) {
        ctx.host.logf(AGES_LOG_ERROR, "audiograph", "state_load: graph %llu is not registered; instance dropped",
                      (unsigned long long)record.graph_id);
        ctx.handles.free(record.id);
        return AGES_OK;
    }
    if (record.sample_rate < AGES_AG_MIN_SAMPLE_RATE || record.sample_rate > AGES_AG_MAX_SAMPLE_RATE ||
        record.block_frames % AGES_AG_BLOCK_ALIGN || record.block_frames < AGES_AG_MIN_BLOCK_FRAMES ||
        record.block_frames > AGES_AG_MAX_BLOCK_FRAMES || !record.command_capacity ||
        record.command_capacity > kMaxCommandCapacity)
        return AGES_ERR_CORRUPT_DATA;

    // The seed of the arena is part of CoreState, which follows.
    CoreState peek;
    BlobReader ahead = r;
    if (ahead.get(&peek) < 0) return AGES_ERR_CORRUPT_DATA;
    Arena* a = nullptr;
    ages_result res = arena_create(ctx.host, graph->plan, ctx.buffers, record.sample_rate, record.block_frames,
                                   record.command_capacity, peek.seed, nullptr, &a);
    if (res < 0) return res;
    res = get_arena(r, ctx, *a, graph->plan->view.header->content_hash == record.content_hash);
    if (res < 0) {
        arena_destroy(ctx.host, a);
        return res;
    }

    slot.latest = a;
    slot.seed = a->core->seed;
    slot.active = a;
    slot.graph = (uint32_t)(graph - ctx.graphs.data());
    slot.desc = {};
    slot.desc.size = sizeof slot.desc;
    slot.desc.version = AGES_AG_INSTANCE_DESC_VERSION;
    slot.desc.graph_id = record.graph_id;
    slot.desc.user = record.user;
    slot.desc.seed = record.desc_seed;
    slot.desc.sample_rate = record.sample_rate;
    slot.desc.block_frames = record.block_frames;
    slot.desc.block_rate = record.block_rate;
    slot.desc.command_capacity = record.command_capacity;
    slot.desc.flags = record.flags;
    slot.status = record.status;
    slot.frames_rendered = record.frames_rendered;
    __atomic_store_n(&slot.id, record.id, __ATOMIC_RELEASE);
    ++graph->instances;
    return AGES_OK;
}

void drop_all_instances(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.handles.size(); ++i) {
        InstanceSlot& slot = ctx.instances[ctx.handles.index_at(i)];
        if (!slot.id) continue;
        slot.id = 0;
        arena_destroy(ctx.host, slot.latest);
        slot.latest = slot.active = nullptr;
        --ctx.graphs[slot.graph].instances;
    }
    ctx.handles.clear();
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    // The audio thread is stopped: finish pending live updates here.
    for (uint32_t i = 0; i < ctx->handles.size(); ++i) {
        InstanceSlot& slot = ctx->instances[ctx->handles.index_at(i)];
        arena_switch(slot, slot.active);
    }
    BlobWriter w(ctx->host, "audiograph", AG_STATE_SCHEMA);
    w.begin_chunk(kTagContext, kContextChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(ctx->handles.size());
    ctx->handles.save(w);
    w.end_chunk();
    for (uint32_t i = 0; i < ctx->handles.size(); ++i) {
        w.begin_chunk(kTagInstance, kInstanceChunkVersion, AGES_CHUNK_REQUIRED);
        put_instance(w, *ctx, ctx->handles.id_at(i), ctx->instances[ctx->handles.index_at(i)]);
        w.end_chunk();
    }
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->handles.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "audiograph");
    if (res < 0) return res;
    if (r.schema() != AG_STATE_SCHEMA) return AGES_ERR_VERSION;

    ages_state_chunk chunk;
    uint32_t instances = 0, loaded = 0;
    bool have_context = false;
    res = AGES_OK;
    while (res >= 0 && r.next_chunk(&chunk)) {
        const bool known = chunk.tag == kTagContext || chunk.tag == kTagInstance;
        if (!known) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) res = AGES_ERR_VERSION;
        } else if (chunk.version < 1 ||
                   chunk.version > (chunk.tag == kTagContext ? kContextChunkVersion : kInstanceChunkVersion)) {
            res = AGES_ERR_VERSION;
        } else if (chunk.tag == kTagContext) {
            if (have_context || r.get(&instances) < 0)
                res = AGES_ERR_CORRUPT_DATA;
            else
                res = ctx->handles.load(r);
            have_context = true;
            if (res >= 0 && (ctx->handles.size() != instances || ctx->handles.slot_count() > AGES_AG_MAX_INSTANCES))
                res = AGES_ERR_CORRUPT_DATA;
        } else {
            res = have_context ? get_instance(r, *ctx) : AGES_ERR_CORRUPT_DATA;
            ++loaded;
        }
    }
    if (res >= 0 && (!have_context || loaded != instances)) res = AGES_ERR_CORRUPT_DATA;
    if (res < 0) drop_all_instances(*ctx);
    return res;
}

} // namespace ag
} // namespace ages
