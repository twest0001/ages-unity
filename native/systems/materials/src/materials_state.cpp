// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: one chunk, MATI = the instance handle pool, then per live instance
// (in id order) its material, options and overrides. Documents are host assets
// and compiled data is rebuilt, so neither is saved. The blob is untrusted.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

constexpr uint32_t kChunkInstances = AGES_FOURCC('M', 'A', 'T', 'I');
constexpr uint32_t kChunkVersion = 1;

void save_instance(BlobWriter& w, const Overrides& ov)
{
    w.put(ov.material_id);
    w.put(ov.max_closures);
    w.put(ov.feature_mask);
    w.put(ov.param_count);
    w.put(ov.texture_count);
    w.put(ov.switch_count);
    if (ov.param_count) w.write(ov.params, ov.param_count * sizeof(ov.params[0]));
    if (ov.texture_count) w.write(ov.textures, ov.texture_count * sizeof(ov.textures[0]));
    if (ov.switch_count) w.write(ov.switches, ov.switch_count * sizeof(ov.switches[0]));
}

// `ov` is zeroed. Whatever it owns on failure is freed by clear_instances().
ages_result load_instance(ages_plugin_ctx& ctx, BlobReader& r, Overrides* ov)
{
    uint32_t head[6];
    if (r.read(head, sizeof(head)) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    ov->material_id = head[0];
    ov->max_closures = head[1];
    ov->feature_mask = head[2];
    const uint32_t params = head[3], textures = head[4], switches = head[5];
    if (!ov->max_closures || ov->max_closures > AGES_MAT_MAX_CLOSURES || (ov->feature_mask & ~AGES_MAT_LAYER_ALL) ||
        params > AGES_MAT_MAX_OVERRIDES || textures > AGES_MAT_MAX_TEXTURES || switches > AGES_MAT_MAX_SWITCHES)
        return AGES_ERR_CORRUPT_DATA;
    if (params) {
        ov->params = ctx.host.alloc<ages_mat_param>(params, AGES_MEM_STATE);
        if (!ov->params) return AGES_ERR_OUT_OF_MEMORY;
        ov->param_cap = params;
        if (r.read(ov->params, params * sizeof(ov->params[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
        ov->param_count = params;
        for (uint32_t i = 0; i < params; ++i)
            if (!param_ok(ov->params[i]) || ov->params[i]._pad0) return AGES_ERR_CORRUPT_DATA;
    }
    if (textures && r.read(ov->textures, textures * sizeof(ov->textures[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    ov->texture_count = textures;
    for (uint32_t i = 0; i < textures; ++i)
        if (!ov->textures[i].default_id || !ov->textures[i].texture_id) return AGES_ERR_CORRUPT_DATA;
    if (switches && r.read(ov->switches, switches * sizeof(ov->switches[0])) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    ov->switch_count = switches;
    for (uint32_t i = 0; i < switches; ++i)
        if (!ov->switches[i].path || ov->switches[i].enabled > 1) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx& ctx, BlobReader& r)
{
    bool seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kChunkInstances) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (seen || chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
        seen = true;
        ages_result res = ctx.instances.load(r);
        if (res != AGES_OK) return res;
        if (ctx.instances.slot_count() > AGES_MAT_MAX_INSTANCES) return AGES_ERR_CORRUPT_DATA;
        if (!ctx.instance_data.resize(ctx.instances.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < ctx.instances.size(); ++i) {
            res = load_instance(ctx, r, &ctx.instance_data[ctx.instances.index_at(i)].ov);
            if (res != AGES_OK) return res;
        }
        if (r.remaining()) return AGES_ERR_CORRUPT_DATA;
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "materials", AGES_MAT_STATE_SCHEMA);
    w.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->instances.save(w);
    for (uint32_t i = 0; i < ctx->instances.size(); ++i)
        save_instance(w, ctx->instance_data[ctx->instances.index_at(i)].ov);
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->instances.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "materials");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_MAT_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_instances();
    res = load_all(*ctx, r);
    if (res != AGES_OK) {
        ctx->clear_instances();  // leave the context valid and empty
        return res;
    }
    // The host re-registered the documents before this call; an instance whose
    // material is missing stays, flagged in the dirty queue.
    rebuild_all(*ctx);
    return AGES_OK;
}

}  // namespace materials
}  // namespace ages
