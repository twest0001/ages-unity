// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Worlds, instances and play commands.
#include "vfx_internal.hpp"

namespace ages {
namespace vfx {
namespace {

// Finite, with a rotation that can be normalised (and is, in place).
bool accept_transform(ages_transform* t)
{
    const float values[10] = {t->rot.x, t->rot.y, t->rot.z, t->rot.w, t->pos.x,
                              t->pos.y, t->pos.z, t->scale.x, t->scale.y, t->scale.z};
    if (!finite_all(values, 10)) return false;
    const double len_sq = double(t->rot.x) * t->rot.x + double(t->rot.y) * t->rot.y + double(t->rot.z) * t->rot.z +
                          double(t->rot.w) * t->rot.w;
    if (!(len_sq > 1e-12 && len_sq < 1e30)) return false;
    const float inv = float(1.0 / __builtin_sqrt(len_sq));
    t->rot.x *= inv;
    t->rot.y *= inv;
    t->rot.z *= inv;
    t->rot.w *= inv;
    t->_pad0 = 0.0f;
    t->_pad1 = 0.0f;
    return true;
}

void kill_emitter(ages_vfx_kernel_emitter* e)
{
    e->flags = 0;
    e->residual_time = 0.0;
    e->group_count = 0;
}

void reset_instance(Instance* inst, bool spawning)
{
    for (uint32_t i = 0; i < inst->emitter_count; ++i) {
        ages_vfx_kernel_reset(&inst->emitters[i]);
        if (!spawning) kill_emitter(&inst->emitters[i]);
    }
    inst->age = 0.0f;
    inst->slot_count = 0;
    inst->group_count = 0;
}

uint32_t instance_state(const Instance& inst)
{
    bool alive = false;
    for (uint32_t i = 0; i < inst.emitter_count; ++i) {
        if (inst.emitters[i].flags & AGES_VFX_KERNEL_SPAWNING) return AGES_VFX_STATE_PLAYING;
        alive = alive || inst.emitters[i].group_count != 0;
    }
    return alive ? AGES_VFX_STATE_STOPPING : AGES_VFX_STATE_STOPPED;
}

}  // namespace

World* find_world(const ages_plugin_ctx* ctx, ages_vfx_world world)
{
    return ctx->worlds.valid(world.id) ? ctx->world_data[HandlePool::index(world.id)] : nullptr;
}

Instance* find_instance(World* world, ages_vfx_instance instance)
{
    return world->instances.valid(instance.id) ? &world->data[HandlePool::index(instance.id)] : nullptr;
}

ages_result bind_instance(const Host& host, const Effect& effect, Instance* inst, bool spawning)
{
    const uint32_t count = effect.header().emitter_count;
    if (count != inst->emitter_count) {
        ages_vfx_kernel_emitter* states = host.alloc<ages_vfx_kernel_emitter>(count, AGES_MEM_STATE);
        if (!states) return AGES_ERR_OUT_OF_MEMORY;
        memset(states, 0, size_t(count) * sizeof(*states));
        host.free(inst->emitters);
        inst->emitters = states;
        inst->emitter_count = count;
    }
    inst->content_hash = effect.header().content_hash;
    reset_instance(inst, spawning);
    return AGES_OK;
}

void release_instance(const Host& host, Instance* inst)
{
    host.free(inst->emitters);
    memset(inst, 0, sizeof(*inst));
}

void destroy_world(const Host& host, World* world)
{
    if (!world) return;
    for (uint32_t i = 0; i < world->instances.size(); ++i)
        release_instance(host, &world->data[world->instances.index_at(i)]);
    host.destroy(world);
}

void destroy_worlds(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World*& slot = ctx->world_data[ctx->worlds.index_at(i)];
        destroy_world(ctx->host, slot);
        slot = nullptr;
    }
    ctx->worlds.clear();
    ctx->world_data.clear();
}

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_vfx_world_desc* desc, ages_vfx_world* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_VFX_WORLD_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->max_instances > AGES_VFX_MAX_INSTANCES) return AGES_VFX_ERR_LIMIT;
    if (ctx->worlds.size() >= AGES_VFX_MAX_WORLDS) return AGES_VFX_ERR_LIMIT;
    World* world = ctx->host.create<World>(ctx->host);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    world->desc = *desc;
    world->desc.size = sizeof(ages_vfx_world_desc);
    world->desc._pad0 = 0;
    if (!world->desc.max_instances) world->desc.max_instances = AGES_VFX_MAX_INSTANCES;
    world->instances.init(ctx->host, world->desc.max_instances);
    const uint64_t id = ctx->worlds.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID ||
        (index >= ctx->world_data.size() && !ctx->world_data.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->worlds.free(id);
        destroy_world(ctx->host, world);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->world_data[index] = world;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_vfx_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    destroy_world(ctx->host, w);
    ctx->world_data[HandlePool::index(world.id)] = nullptr;
    ctx->worlds.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL world_info(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_world_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_VFX_WORLD_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    out->instance_count = w->instances.size();
    out->batch_count = w->batches.size();
    uint32_t slots = 0;
    for (const ages_vfx_batch& b : w->batches) slots += b.slot_count;
    out->slot_count = slots;
    out->dropped_groups = w->dropped_groups;
    out->user = w->desc.user;
    return AGES_OK;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_instance_desc* desc,
                                      ages_vfx_instance* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_VFX_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Effect* effect = find_effect(ctx, desc->effect_id);
    if (!effect) return AGES_ERR_NOT_FOUND;
    ages_transform transform = desc->transform;
    if (!accept_transform(&transform) || !finite_all(desc->wind, 3) || !finite_all(desc->params, 16) ||
        (desc->flags & ~AGES_VFX_INSTANCE_PAUSED))
        return AGES_ERR_INVALID_ARG;
    if (w->instances.size() >= w->desc.max_instances) return AGES_VFX_ERR_LIMIT;

    Instance inst;
    memset(&inst, 0, sizeof(inst));
    inst.effect_id = desc->effect_id;
    inst.seed = desc->seed;
    inst.transform = transform;
    memcpy(inst.wind, desc->wind, sizeof(inst.wind));
    memcpy(inst.params, desc->params, sizeof(inst.params));
    const ages_result r = bind_instance(ctx->host, *effect, &inst, !(desc->flags & AGES_VFX_INSTANCE_PAUSED));
    if (r != AGES_OK) return r;

    const uint64_t id = w->instances.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= w->data.size() && !w->data.resize(index + 1))) {
        if (id != AGES_NULL_ID) w->instances.free(id);
        release_instance(ctx->host, &inst);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->data[index] = inst;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Instance* inst = find_instance(w, instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    release_instance(ctx->host, inst);
    w->instances.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, ages_vfx_world world,
                                       const ages_vfx_instance_update* updates, uint32_t count)
{
    if (!ctx || (!updates && count)) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_vfx_instance_update& u = updates[i];
        Instance* inst = find_instance(w, u.instance);
        ages_result r = inst ? AGES_OK : AGES_ERR_INVALID_HANDLE;
        if (inst) {
            if (u.mask & AGES_VFX_UPDATE_TRANSFORM) {
                ages_transform t = u.transform;
                if (accept_transform(&t)) inst->transform = t;
                else r = AGES_ERR_INVALID_ARG;
            }
            if (u.mask & AGES_VFX_UPDATE_WIND) {
                if (finite_all(u.wind, 3)) memcpy(inst->wind, u.wind, sizeof(inst->wind));
                else r = AGES_ERR_INVALID_ARG;
            }
            if (u.mask & AGES_VFX_UPDATE_PARAMS) {
                if (finite_all(u.params, 16)) memcpy(inst->params, u.params, sizeof(inst->params));
                else r = AGES_ERR_INVALID_ARG;
            }
        }
        if (result == AGES_OK) result = r;
    }
    return result;
}

ages_result AGES_CALL instance_play(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                    uint32_t command)
{
    if (!ctx || command > AGES_VFX_RESTART) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    Instance* inst = find_instance(w, instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Effect* effect = find_effect(ctx, inst->effect_id);

    if (command == AGES_VFX_RESTART) {
        reset_instance(inst, true);
        return AGES_OK;
    }
    for (uint32_t i = 0; i < inst->emitter_count; ++i) {
        ages_vfx_kernel_emitter& e = inst->emitters[i];
        if (command == AGES_VFX_STOP) {
            ages_vfx_kernel_stop(&e);
        } else if (command == AGES_VFX_KILL) {
            kill_emitter(&e);
        } else if (!(e.flags & AGES_VFX_KERNEL_SPAWNING)) {
            // PLAY: a finished emitter starts over (ids continue); a stopped one resumes.
            const uint32_t loops = effect && i < effect->header().emitter_count ? effect->emitters()[i].loop_count : 0;
            if (loops && e.loop_index >= loops) e.loop_index = 0;
            e.flags |= AGES_VFX_KERNEL_SPAWNING;
            e.loop_end = e.age;
            e.residual_time = 0.0;
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                    ages_vfx_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_VFX_INSTANCE_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Instance* inst = find_instance(w, instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    out->effect_id = inst->effect_id;
    out->state = instance_state(*inst);
    out->age = inst->age;
    out->slot_count = inst->slot_count;
    out->group_count = inst->group_count;
    out->_pad0 = 0;
    return AGES_OK;
}

}  // namespace vfx
}  // namespace ages
