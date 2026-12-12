// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: FRPL (handle pool) then FRIN (one record per live instance).
// Rigs are not saved; the host re-registers them. The blob is untrusted.
#include "internal.hpp"

namespace ages {
namespace facerig {
namespace {

constexpr uint32_t kChunkVersion = 1;

void put_floats(BlobWriter& w, const float* v, uint32_t n)
{
    if (n) w.write(v, uint64_t(n) * sizeof(float));
}

ages_result get_floats(BlobReader& r, float* v, uint32_t n)
{
    if (n && r.read(v, uint64_t(n) * sizeof(float)) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < n; ++i)
        if (!finite(v[i])) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result load_instance(ages_plugin_ctx* ctx, BlobReader& r, Instance* inst)
{
    if (r.get(&inst->rig) != AGES_OK || r.get(&inst->user_data) != AGES_OK || r.get(&inst->lod) != AGES_OK ||
        r.get(&inst->source) != AGES_OK || r.get(&inst->gui_count) != AGES_OK ||
        r.get(&inst->raw_count) != AGES_OK || r.get(&inst->mask_count) != AGES_OK)
        return AGES_ERR_CORRUPT_DATA;
    if (!inst->rig || inst->lod >= AGES_FACERIG_MAX_LODS || inst->source > kSourceGui ||
        inst->gui_count > AGES_FACERIG_MAX_ITEMS || inst->raw_count > AGES_FACERIG_MAX_ITEMS ||
        inst->mask_count > AGES_FACERIG_MAX_ITEMS ||
        (uint64_t(inst->gui_count) + inst->raw_count + inst->mask_count) * sizeof(float) > r.remaining())
        return AGES_ERR_CORRUPT_DATA;
    if (!bind_instance(ctx->host, inst, nullptr)) return AGES_ERR_OUT_OF_MEMORY;
    if (get_floats(r, inst->gui, inst->gui_count) != AGES_OK || get_floats(r, inst->raw, inst->raw_count) != AGES_OK ||
        get_floats(r, inst->mask, inst->mask_count) != AGES_OK)
        return AGES_ERR_CORRUPT_DATA;
    const Rig* rig = ctx->find_rig(inst->rig);
    if (rig && !bind_instance(ctx->host, inst, rig)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    bool have_pool = false, have_instances = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_FACERIG_CHUNK_POOL) {
            if (have_pool || chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
            have_pool = true;
            const ages_result res = ctx->pool.load(r);
            if (res != AGES_OK) return res;
            if (ctx->pool.slot_count() > AGES_FACERIG_MAX_INSTANCES || r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
        } else if (chunk.tag == AGES_FACERIG_CHUNK_INSTANCES) {
            if (!have_pool || have_instances || chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
            have_instances = true;
            if (!ctx->instances.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
                const ages_result res = load_instance(ctx, r, &ctx->instances[ctx->pool.index_at(i)]);
                if (res != AGES_OK) return res;
            }
            if (r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return have_pool && have_instances ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_FACERIG_SYSTEM_NAME, AGES_FACERIG_STATE_SCHEMA);
    w.begin_chunk(AGES_FACERIG_CHUNK_POOL, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(w);
    w.end_chunk();
    w.begin_chunk(AGES_FACERIG_CHUNK_INSTANCES, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const Instance& inst = ctx->instances[ctx->pool.index_at(i)];
        w.put(inst.rig);
        w.put(inst.user_data);
        w.put(inst.lod);
        w.put(inst.source);
        w.put(inst.gui_count);
        w.put(inst.raw_count);
        w.put(inst.mask_count);
        put_floats(w, inst.gui, inst.gui_count);
        put_floats(w, inst.raw, inst.raw_count);
        put_floats(w, inst.mask, inst.mask_count);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->pool.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, AGES_FACERIG_SYSTEM_NAME);
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_FACERIG_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_instances(ctx);
    res = load_all(ctx, r);
    if (res != AGES_OK) clear_instances(ctx); // leave the context valid and empty
    return res;
}

}  // namespace facerig
}  // namespace ages
