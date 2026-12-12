// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: VFXW (worlds), VFXI (instances), VFXE (emitter states and their
// spawn groups), in that order. Effects are host assets and are not saved: the
// host registers them again before state_load. Particles are not saved: they
// follow from the spawn groups. The blob is untrusted.
#include "vfx_internal.hpp"

namespace ages {
namespace vfx {
namespace {

constexpr uint32_t kChunkWorlds = AGES_FOURCC('V', 'F', 'X', 'W');
constexpr uint32_t kChunkInstances = AGES_FOURCC('V', 'F', 'X', 'I');
constexpr uint32_t kChunkEmitters = AGES_FOURCC('V', 'F', 'X', 'E');
constexpr uint32_t kChunkVersion = 1;

#define GET(x)                                                 \
    do {                                                       \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

bool sane_time(double t) { return t >= 0.0 && t < 1e12; }

void save_emitter(BlobWriter& w, const ages_vfx_kernel_emitter& e)
{
    w.put(e.age);
    w.put(e.loop_end);
    w.put(e.residual_time);
    w.put(e.loop_index);
    w.put(e.next_id);
    w.put(e.flags);
    w.put(e.group_count);
    for (uint32_t g = 0; g < e.group_count; ++g) w.put(e.groups[g]);
}

ages_result load_emitter(BlobReader& r, ages_vfx_kernel_emitter* e)
{
    GET(e->age);
    GET(e->loop_end);
    GET(e->residual_time);
    GET(e->loop_index);
    GET(e->next_id);
    GET(e->flags);
    GET(e->group_count);
    if (!sane_time(e->age) || !sane_time(e->loop_end) || !(e->residual_time > -1e7 && e->residual_time < 1e7) ||
        (e->flags & ~AGES_VFX_KERNEL_SPAWNING) || e->group_count > AGES_VFX_MAX_SPAWN_GROUPS)
        return AGES_ERR_CORRUPT_DATA;
    // A spawning emitter never lags its age; accepting one would make step() loop
    // once per missed loop.
    if ((e->flags & AGES_VFX_KERNEL_SPAWNING) && e->loop_end < e->age) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < e->group_count; ++i) {
        ages_vfx_kernel_group& g = e->groups[i];
        GET(g);
        if (!(g.start_time > -1e12 && g.start_time < 1e12) || !(g.interval >= 0.0f && __builtin_isfinite(g.interval)) ||
            !(g.probability >= 0.0f && g.probability <= 1.0f) ||
            !(g.lifetime_min >= 0.0f && g.lifetime_min <= g.lifetime_max && __builtin_isfinite(g.lifetime_max)) ||
            !(double(g.count) <= double(AGES_VFX_MAX_PER_LOOP) * 2.0))
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

void save_instance(BlobWriter& w, const Instance& inst)
{
    w.put(inst.effect_id);
    w.put(inst.seed);
    w.put(inst.content_hash);
    w.put(inst.emitter_count);
    w.put(inst.transform);
    for (float v : inst.wind) w.put(v);
    for (float v : inst.params) w.put(v);
    w.put(inst.age);
}

ages_result load_instance(const Host& host, BlobReader& r, Instance* inst)
{
    uint32_t emitters = 0;
    GET(inst->effect_id);
    GET(inst->seed);
    GET(inst->content_hash);
    GET(emitters);
    GET(inst->transform);
    for (float& v : inst->wind) GET(v);
    for (float& v : inst->params) GET(v);
    GET(inst->age);
    const ages_transform& t = inst->transform;
    const float values[10] = {t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.pos.x,
                              t.pos.y, t.pos.z, t.scale.x, t.scale.y, t.scale.z};
    if (!inst->effect_id || emitters < 1 || emitters > AGES_VFX_MAX_EMITTERS || !finite_all(values, 10) ||
        !finite_all(inst->wind, 3) || !finite_all(inst->params, 16) || !(inst->age >= 0.0f))
        return AGES_ERR_CORRUPT_DATA;
    inst->emitters = host.alloc<ages_vfx_kernel_emitter>(emitters, AGES_MEM_STATE);
    if (!inst->emitters) return AGES_ERR_OUT_OF_MEMORY;
    memset(inst->emitters, 0, size_t(emitters) * sizeof(*inst->emitters));
    inst->emitter_count = emitters;
    return AGES_OK;
}

ages_result open_chunk(BlobReader& r, uint32_t tag)
{
    ages_state_chunk c;
    if (!r.next_chunk(&c) || c.tag != tag) return AGES_ERR_CORRUPT_DATA;
    return c.version == kChunkVersion ? AGES_OK : AGES_ERR_VERSION;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = open_chunk(r, kChunkWorlds);
    if (res != AGES_OK) return res;
    res = ctx->worlds.load(r);
    if (res != AGES_OK) return res;
    if (!ctx->world_data.resize(ctx->worlds.slot_count())) {
        ctx->worlds.clear();
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World* w = ctx->host.create<World>(ctx->host);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        ctx->world_data[ctx->worlds.index_at(i)] = w;
        GET(w->desc.size);
        GET(w->desc.version);
        GET(w->desc.max_instances);
        GET(w->desc._pad0);
        GET(w->desc.user);
        GET(w->dropped_groups);
        if (w->desc.size != sizeof(ages_vfx_world_desc) || w->desc.version != AGES_VFX_WORLD_DESC_VERSION ||
            w->desc.max_instances < 1 || w->desc.max_instances > AGES_VFX_MAX_INSTANCES)
            return AGES_ERR_CORRUPT_DATA;
        w->instances.init(ctx->host, w->desc.max_instances);
    }

    res = open_chunk(r, kChunkInstances);
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World* w = ctx->world_data[ctx->worlds.index_at(i)];
        res = w->instances.load(r);
        if (res != AGES_OK) return res;
        if (!w->data.resize(w->instances.slot_count())) {
            w->instances.clear();
            return AGES_ERR_OUT_OF_MEMORY;
        }
        for (uint32_t k = 0; k < w->instances.size(); ++k) {
            res = load_instance(ctx->host, r, &w->data[w->instances.index_at(k)]);
            if (res != AGES_OK) return res;
        }
    }

    res = open_chunk(r, kChunkEmitters);
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World* w = ctx->world_data[ctx->worlds.index_at(i)];
        for (uint32_t k = 0; k < w->instances.size(); ++k) {
            Instance& inst = w->data[w->instances.index_at(k)];
            for (uint32_t e = 0; e < inst.emitter_count; ++e) {
                res = load_emitter(r, &inst.emitters[e]);
                if (res != AGES_OK) return res;
            }
            // An effect that changed shape or content since the save starts over.
            const Effect* effect = find_effect(ctx, inst.effect_id);
            if (effect && (effect->header().content_hash != inst.content_hash ||
                           effect->header().emitter_count != inst.emitter_count)) {
                res = bind_instance(ctx->host, *effect, &inst, true);
                if (res != AGES_OK) return res;
            }
        }
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "vfx", AGES_VFX_STATE_SCHEMA);

    w.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->worlds.save(w);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World* world = ctx->world_data[ctx->worlds.index_at(i)];
        w.put(world->desc.size);
        w.put(world->desc.version);
        w.put(world->desc.max_instances);
        w.put(world->desc._pad0);
        w.put(world->desc.user);
        w.put(world->dropped_groups);
    }
    w.end_chunk();

    w.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World* world = ctx->world_data[ctx->worlds.index_at(i)];
        world->instances.save(w);
        for (uint32_t k = 0; k < world->instances.size(); ++k)
            save_instance(w, world->data[world->instances.index_at(k)]);
    }
    w.end_chunk();

    w.begin_chunk(kChunkEmitters, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World* world = ctx->world_data[ctx->worlds.index_at(i)];
        for (uint32_t k = 0; k < world->instances.size(); ++k) {
            const Instance& inst = world->data[world->instances.index_at(k)];
            for (uint32_t e = 0; e < inst.emitter_count; ++e) save_emitter(w, inst.emitters[e]);
        }
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "vfx");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_VFX_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->worlds.clear();
    res = load_all(ctx, r);
    if (res != AGES_OK) destroy_worlds(ctx);  // leave the context valid and empty
    return res;
}

}  // namespace vfx
}  // namespace ages
