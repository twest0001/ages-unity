// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: SDFS (scenes), SDFI (instances), SDFV (views). Meshes are not saved:
// the host registers them again before state_load. Bakes are not saved.
#include <string.h>

#include "sdf_core.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kChunkScenes = AGES_FOURCC('S', 'D', 'F', 'S');
constexpr uint32_t kChunkInstances = AGES_FOURCC('S', 'D', 'F', 'I');
constexpr uint32_t kChunkViews = AGES_FOURCC('S', 'D', 'F', 'V');
constexpr uint32_t kVersion = 1;

void destroy_all(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < AGES_SDF_MAX_SCENES; ++i) {
        scene_free(ctx, ctx.scene_slots[i]);
        ctx.scene_slots[i] = nullptr;
    }
    ctx.scenes.clear();
    // A load starts without scenes, so every use came from it.
    for (uint32_t i = 0; i < ctx.mesh_slots.size(); ++i) ctx.mesh_slots[i].users = 0;
}

ages_result load_scenes(ages_plugin_ctx& ctx, BlobReader& r)
{
    ages_result res = ctx.scenes.load(r);
    if (res != AGES_OK) return res;
    if (ctx.scenes.slot_count() > AGES_SDF_MAX_SCENES) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < ctx.scenes.size(); ++i) {
        ages_sdf_scene_desc desc;
        if ((res = r.get(&desc)) != AGES_OK) return res;
        if (desc.max_instances > AGES_SDF_MAX_INSTANCES) return AGES_ERR_CORRUPT_DATA;
        Scene* s = scene_new(ctx, desc);
        if (!s) return AGES_ERR_OUT_OF_MEMORY;
        ctx.scene_slots[ctx.scenes.index_at(i)] = s;
    }
    return AGES_OK;
}

bool ctx_has_mesh(const Scene& s, uint64_t id) { return s.mesh_ids->find(id, nullptr); }

ages_result load_instances(ages_plugin_ctx& ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx.scenes.size(); ++i) {
        Scene& s = *ctx.scene_slots[ctx.scenes.index_at(i)];
        ages_result res = s.instances.load(r);
        if (res != AGES_OK) return res;
        if (s.instances.slot_count() > s.desc.max_instances) return AGES_ERR_CORRUPT_DATA;
        if (!s.instance_slots.resize(s.instances.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t k = 0; k < s.instances.size(); ++k) {
            ages_sdf_instance_desc desc;
            if ((res = r.get(&desc)) != AGES_OK) return res;
            if (!ctx_has_mesh(s, desc.mesh.id)) return AGES_ERR_NOT_FOUND;
            if (!instance_desc_valid(s, desc)) return AGES_ERR_CORRUPT_DATA;
            Instance& inst = s.instance_slots[s.instances.index_at(k)];
            instance_set(s, inst, desc);
            inst.desc = desc;  // keep the saved bits: normalising again may differ
            ++(*s.mesh_slots)[inst.mesh].users;
        }
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx& ctx, BlobReader& r)
{
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kChunkScenes ? 1u : chunk.tag == kChunkInstances ? 2u
                             : chunk.tag == kChunkViews ? 4u : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kVersion || (seen & bit) || (bit != 1u && !(seen & 1u)) || (bit == 4u && !(seen & 2u)))
            return AGES_ERR_CORRUPT_DATA;
        seen |= bit;
        ages_result res = AGES_OK;
        if (bit == 1u) {
            res = load_scenes(ctx, r);
        } else if (bit == 2u) {
            res = load_instances(ctx, r);
            // Build the trees before views load: nothing is pending afterwards.
            for (uint32_t i = 0; res == AGES_OK && i < ctx.scenes.size(); ++i)
                res = scene_commit_now(ctx, *ctx.scene_slots[ctx.scenes.index_at(i)]);
        } else {
            for (uint32_t i = 0; res == AGES_OK && i < ctx.scenes.size(); ++i)
                res = views_load(ctx, *ctx.scene_slots[ctx.scenes.index_at(i)], r);
        }
        if (res != AGES_OK) return res;
    }
    return (seen & 3u) == 3u ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "sdf", AGES_SDF_STATE_SCHEMA);

    w.begin_chunk(kChunkScenes, kVersion, AGES_CHUNK_REQUIRED);
    ctx->scenes.save(w);
    for (uint32_t i = 0; i < ctx->scenes.size(); ++i) {
        const Scene& s = *ctx->scene_slots[ctx->scenes.index_at(i)];
        w.put(s.desc);
    }
    w.end_chunk();

    w.begin_chunk(kChunkInstances, kVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->scenes.size(); ++i) {
        const Scene& s = *ctx->scene_slots[ctx->scenes.index_at(i)];
        s.instances.save(w);
        for (uint32_t k = 0; k < s.instances.size(); ++k) w.put(s.instance_slots[s.instances.index_at(k)].desc);
    }
    w.end_chunk();

    w.begin_chunk(kChunkViews, kVersion, 0);
    for (uint32_t i = 0; i < ctx->scenes.size(); ++i) views_save(*ctx->scene_slots[ctx->scenes.index_at(i)], w);
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->scenes.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "sdf");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_SDF_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->scenes.clear();
    res = load_all(*ctx, r);
    if (res != AGES_OK) destroy_all(*ctx);  // leave the context valid and empty
    return res;
}

}  // namespace ages::sdf
