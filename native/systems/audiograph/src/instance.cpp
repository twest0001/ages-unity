// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The instance table, commands, live update and collection (control thread; DESIGN
// sections 6.4 to 6.6).
#include <string.h>

#include "epic/graph/settings.hpp"
#include "epic/graph/variable_ops.hpp"
#include "src/api.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

uint64_t mix(uint64_t z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// Free the arenas behind `a` that the audio thread has left.
uint64_t free_retired(const Host& host, Arena* a)
{
    uint64_t freed = 0;
    while (a->older) {
        Arena* old = a->older;
        if (__atomic_load_n(&old->retired, __ATOMIC_ACQUIRE)) {
            // Everything older was left before this one.
            a->older = nullptr;
            while (old) {
                Arena* next = old->older;
                freed += old->bytes;
                arena_destroy(host, old);
                old = next;
            }
            break;
        }
        a = old;
    }
    return freed;
}

void free_chain(const Host& host, Arena* a)
{
    while (a) {
        Arena* older = a->older;
        arena_destroy(host, a);
        a = older;
    }
}

// The command in the form the audio thread applies, or an error.
ages_result check_command(const Arena& a, const ages_ag_command& c, Command* out)
{
    const Plan& plan = *a.plan;
    const GraphView& v = plan.view;
    *out = Command{c.at_frame, c.bits, c.kind, c.index, c.type, 0};
    switch (c.kind) {
    case AGES_AG_CMD_SET: {
        if (c.index >= v.header->input_count) return AGES_ERR_INVALID_ARG;
        const ages_ag_input_def& d = v.inputs[c.index];
        if ((d.flags & (AGES_AG_VERTEX_PRIVATE | AGES_AG_VERTEX_CONSTRUCTOR)) || c.type != d.type)
            return AGES_ERR_INVALID_ARG;
        if (type_is_array(d.type)) return AGES_ERR_UNSUPPORTED; // host-set arrays come later
        if (d.type == AGES_AG_TYPE_TRIGGER || d.type == AGES_AG_TYPE_STRING) return AGES_ERR_INVALID_ARG;
        if (d.type == AGES_AG_TYPE_BOOL && c.bits > 1) return AGES_ERR_INVALID_ARG;
        return AGES_OK;
    }
    case AGES_AG_CMD_TRIGGER: {
        if (c.index >= v.header->input_count) return AGES_ERR_INVALID_ARG;
        const ages_ag_input_def& d = v.inputs[c.index];
        if ((d.flags & (AGES_AG_VERTEX_PRIVATE | AGES_AG_VERTEX_CONSTRUCTOR)) || d.type != AGES_AG_TYPE_TRIGGER)
            return AGES_ERR_INVALID_ARG;
        return AGES_OK;
    }
    case AGES_AG_CMD_RESET: return AGES_OK;
    case AGES_AG_CMD_PROBE: {
        if (c.index >= AGES_AG_MAX_PROBES) return AGES_ERR_INVALID_ARG;
        if (!c.bits) return AGES_OK;
        for (uint32_t n = 0; n < plan.nodes.size(); ++n) {
            const PlanNode& node = plan.nodes[n];
            if (node.uid != c.bits) continue;
            const uint32_t outputs = node.var_role == kVarSet ? 0 : node.op->output_count;
            return c.type >= 0 && (uint32_t)c.type < outputs ? AGES_OK : AGES_ERR_INVALID_ARG;
        }
        return AGES_ERR_NOT_FOUND;
    }
    default: return AGES_ERR_INVALID_ARG;
    }
}

} // namespace

bool instances_init(ages_plugin_ctx& ctx)
{
    ctx.instances = ctx.host.alloc<InstanceSlot>(AGES_AG_MAX_INSTANCES, AGES_MEM_STATE);
    if (!ctx.instances) return false;
    memset(ctx.instances, 0, sizeof(InstanceSlot) * AGES_AG_MAX_INSTANCES);
    return true;
}

void instances_shutdown(ages_plugin_ctx& ctx)
{
    if (!ctx.instances) return;
    for (uint32_t i = 0; i < AGES_AG_MAX_INSTANCES; ++i)
        if (ctx.instances[i].id) free_chain(ctx.host, ctx.instances[i].latest);
    ctx.host.free(ctx.instances);
    ctx.instances = nullptr;
    ctx.handles.clear();
}

InstanceSlot* instance_lookup(ages_plugin_ctx& ctx, ages_ag_instance instance)
{
    return ctx.handles.valid(instance.id) ? &ctx.instances[HandlePool::index(instance.id)] : nullptr;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_ag_instance_desc* desc, ages_ag_instance* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof *desc || desc->version < AGES_AG_INSTANCE_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->sample_rate < AGES_AG_MIN_SAMPLE_RATE || desc->sample_rate > AGES_AG_MAX_SAMPLE_RATE ||
        (desc->flags & ~AGES_AG_INSTANCE_PLAY) || desc->command_capacity > kMaxCommandCapacity)
        return AGES_ERR_INVALID_ARG;
    if (desc->block_frames && (desc->block_frames % AGES_AG_BLOCK_ALIGN ||
                               desc->block_frames < AGES_AG_MIN_BLOCK_FRAMES ||
                               desc->block_frames > AGES_AG_MAX_BLOCK_FRAMES))
        return AGES_ERR_INVALID_ARG;
    if (!(desc->block_rate >= 0.0f && desc->block_rate <= 1.0e9f)) return AGES_ERR_INVALID_ARG;
    GraphEntry* graph = graph_lookup(*ctx, desc->graph_id);
    if (!graph) return AGES_ERR_NOT_FOUND;

    const float rate = desc->block_rate > 0.0f ? desc->block_rate : AGES_AG_DEFAULT_BLOCK_RATE;
    const uint32_t block_frames =
        desc->block_frames ? desc->block_frames : (uint32_t)block_frames_for((int32_t)desc->sample_rate, rate);
    const uint32_t capacity = desc->command_capacity ? desc->command_capacity : AGES_AG_DEFAULT_COMMANDS;

    const uint64_t id = ctx->handles.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t seed = desc->seed ? desc->seed : mix(id);
    Arena* arena = nullptr;
    const ages_result r = arena_create(ctx->host, graph->plan, ctx->buffers, desc->sample_rate, block_frames,
                                       capacity, seed, nullptr, &arena);
    if (r < 0) {
        ctx->handles.free(id);
        return r;
    }
    const Plan& plan = *graph->plan;
    if ((desc->flags & AGES_AG_INSTANCE_PLAY) && plan.play_input != AGES_AG_NONE)
        reinterpret_cast<Trigger*>(arena->slot_ptr[plan.graph_input_slots[plan.play_input]])->trigger_frame(0);

    InstanceSlot& slot = ctx->instances[HandlePool::index(id)];
    slot.latest = arena;
    slot.seed = seed;
    slot.graph = (uint32_t)(graph - ctx->graphs.data());
    slot.desc = *desc;
    slot.desc.size = sizeof slot.desc;
    slot.desc.block_frames = block_frames;
    slot.desc.command_capacity = capacity;
    slot.frames_rendered = 0;
    slot.status = AGES_AG_STATUS_PLAYING;
    __atomic_store_n(&slot.active, arena, __ATOMIC_RELAXED);
    __atomic_store_n(&slot.id, id, __ATOMIC_RELEASE); // publish
    ++graph->instances;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_ag_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    InstanceSlot* slot = instance_lookup(*ctx, instance);
    if (!slot) return AGES_ERR_INVALID_HANDLE;
    __atomic_store_n(&slot->id, (uint64_t)0, __ATOMIC_RELEASE);
    free_chain(ctx->host, slot->latest);
    slot->latest = nullptr;
    slot->active = nullptr;
    --ctx->graphs[slot->graph].instances;
    ctx->handles.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_post(ages_plugin_ctx* ctx, const ages_ag_command* commands, uint32_t count)
{
    if (!ctx || (count && !commands)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        InstanceSlot* slot = instance_lookup(*ctx, commands[i].instance);
        ages_result r = AGES_ERR_INVALID_HANDLE;
        Command cmd = {};
        if (slot) r = check_command(*slot->latest, commands[i], &cmd);
        if (r == AGES_OK) {
            Arena& a = *slot->latest;
            const uint32_t head = __atomic_load_n(&a.ring_head, __ATOMIC_ACQUIRE);
            const uint32_t tail = __atomic_load_n(&a.ring_tail, __ATOMIC_RELAXED);
            if (tail - head >= a.capacity) {
                r = AGES_ERR_BUFFER_TOO_SMALL;
            } else {
                a.ring[tail & (a.ring_size - 1)] = cmd;
                __atomic_store_n(&a.ring_tail, tail + 1, __ATOMIC_RELEASE);
            }
        }
        if (r < 0 && first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_ag_instance instance, ages_ag_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof *out || out->version < AGES_AG_INSTANCE_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    InstanceSlot* slot = instance_lookup(*ctx, instance);
    if (!slot) return AGES_ERR_INVALID_HANDLE;
    const Arena& a = *slot->latest;
    out->graph_id = ctx->graphs[slot->graph].id;
    out->user = slot->desc.user;
    out->frames_rendered = __atomic_load_n(&slot->frames_rendered, __ATOMIC_RELAXED);
    out->arena_bytes = a.bytes;
    out->sample_rate = (uint32_t)a.settings.sample_rate;
    out->block_frames = (uint32_t)a.settings.block_frames;
    out->channels = a.plan->channels;
    out->status = __atomic_load_n(&slot->status, __ATOMIC_RELAXED);
    out->queue_used = __atomic_load_n(&a.ring_tail, __ATOMIC_RELAXED) - __atomic_load_n(&a.ring_head, __ATOMIC_RELAXED);
    out->queue_capacity = a.capacity;
    return AGES_OK;
}

ages_result instances_live_update(ages_plugin_ctx& ctx, uint32_t graph, Plan* plan)
{
    Array<uint32_t> slots(ctx.host, AGES_MEM_TEMP);
    Array<Arena*> arenas(ctx.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < ctx.handles.size(); ++i) {
        const uint32_t index = ctx.handles.index_at(i);
        if (ctx.instances[index].graph != graph) continue;
        if (!slots.push(index)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (!arenas.resize(slots.size())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < slots.size(); ++i) {
        const InstanceSlot& slot = ctx.instances[slots[i]];
        const Arena& from = *slot.latest;
        const ages_result r = arena_create(ctx.host, plan, ctx.buffers, slot.desc.sample_rate, slot.desc.block_frames,
                                           slot.desc.command_capacity, slot.seed, from.plan, &arenas[i]);
        if (r < 0) {
            while (i-- > 0) arena_destroy(ctx.host, arenas[i]);
            return r;
        }
        arena_map(*arenas[i], from);
    }
    for (uint32_t i = 0; i < slots.size(); ++i) {
        InstanceSlot& slot = ctx.instances[slots[i]];
        Arena* from = slot.latest;
        arenas[i]->older = from;
        slot.latest = arenas[i];
        __atomic_store_n(&from->next, arenas[i], __ATOMIC_RELEASE);
    }
    return AGES_OK;
}

ages_result AGES_CALL collect(ages_plugin_ctx* ctx, uint64_t* out_freed_bytes)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    uint64_t freed = 0;
    for (uint32_t i = 0; i < ctx->handles.size(); ++i)
        freed += free_retired(ctx->host, ctx->instances[ctx->handles.index_at(i)].latest);
    if (out_freed_bytes) *out_freed_bytes = freed;
    return AGES_OK;
}

} // namespace ag
} // namespace ages
