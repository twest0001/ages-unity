// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The APLR chunk: the handle pool, then every live player in id order
// (skeleton, user data, layer and curve counts, curve ids, layers).
#include <string.h>

#include "context.hpp"

// AGES_TEST_STATE_SCHEMA builds a test-only image (native/tests/loader/anim_swap_refusal.cpp)
// that writes and reads only that schema while its descriptor still claims to read 1:
// a format change that forgot its migration.
#ifdef AGES_TEST_STATE_SCHEMA
#define ANIM_STATE_SCHEMA AGES_TEST_STATE_SCHEMA
#else
#define ANIM_STATE_SCHEMA AGES_ANIM_STATE_SCHEMA
#endif

namespace ages {
namespace anim {
namespace {

constexpr uint32_t kPlayersVersion = 1;

bool valid_slot(const ages_plugin_ctx* ctx, const Slot& s, uint64_t skeleton_hash)
{
    if (!s.clip) return true;
    ClipView clip;
    return ctx->registry.clip(s.clip, &clip) && clip.skeleton_hash == skeleton_hash && s.time >= 0.0f &&
           s.time <= clip.duration && finitef(s.rate) && s.weight >= 0.0f && s.weight <= 1.0f &&
           s.start_weight >= 0.0f && s.start_weight <= 1.0f && s.target_weight >= 0.0f && s.target_weight <= 1.0f &&
           finitef(s.blend_time) && s.blend_time >= 0.0f && finitef(s.blend_elapsed) && s.blend_elapsed >= 0.0f;
}

ages_result load_player(ages_plugin_ctx* ctx, BlobReader& r, uint32_t index)
{
    Player* p = ctx->host.alloc<Player>(1, AGES_MEM_STATE);
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    memset(p, 0, sizeof *p);
    ctx->players[index] = p;  // destroy_players frees it on any failure below
    ages_result res;
    if ((res = r.get(&p->skeleton)) < 0 || (res = r.get(&p->user_data)) < 0 || (res = r.get(&p->layer_count)) < 0 ||
        (res = r.get(&p->curve_count)) < 0)
        return res;
    if (p->layer_count == 0 || p->layer_count > AGES_ANIM_MAX_LAYERS || p->curve_count > AGES_ANIM_MAX_CURVES)
        return AGES_ERR_CORRUPT_DATA;
    SkeletonView skel;
    if (!ctx->registry.skeleton(p->skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if (!reserve_scratch(ctx, skel.bone_count)) return AGES_ERR_OUT_OF_MEMORY;
    if (p->curve_count) {
        p->curve_ids = ctx->host.alloc<uint32_t>(p->curve_count, AGES_MEM_STATE);
        if (!p->curve_ids) return AGES_ERR_OUT_OF_MEMORY;
        if ((res = r.read(p->curve_ids, uint64_t(p->curve_count) * 4)) < 0) return res;
    }
    if ((res = r.read(p->layers, sizeof p->layers)) < 0) return res;
    for (const Layer& layer : p->layers) {
        MaskView mask;
        if (layer.mask && (!ctx->registry.mask(layer.mask, &mask) || mask.skeleton_hash != skel.content_hash))
            return AGES_ERR_NOT_FOUND;
        if ((layer.mode != AGES_ANIM_LAYER_OVERRIDE && layer.mode != AGES_ANIM_LAYER_ADDITIVE) ||
            !(layer.weight >= 0.0f && layer.weight <= 1.0f) || !finitef(layer.start_weight) ||
            !finitef(layer.target_weight) || !finitef(layer.blend_time) || !finitef(layer.blend_elapsed))
            return AGES_ERR_CORRUPT_DATA;
        for (const Slot& s : layer.slots)
            if (!valid_slot(ctx, s, skel.content_hash)) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, AGES_ANIM_SYSTEM_NAME);
    if (res < 0) return res;
    if (r.schema() != ANIM_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_ANIM_CHUNK_PLAYERS && chunk.version == kPlayersVersion && !seen) {
            if ((res = ctx->pool.load(r)) < 0) return res;
            if (!ctx->players.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t n = 0; n < ctx->pool.size(); ++n)
                if ((res = load_player(ctx, r, ctx->pool.index_at(n))) < 0) return res;
            seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_ANIM_SYSTEM_NAME, ANIM_STATE_SCHEMA);
    w.begin_chunk(AGES_ANIM_CHUNK_PLAYERS, kPlayersVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(w);
    for (uint32_t n = 0; n < ctx->pool.size(); ++n) {
        const Player& p = *ctx->players[ctx->pool.index_at(n)];
        w.put(p.skeleton);
        w.put(p.user_data);
        w.put(p.layer_count);
        w.put(p.curve_count);
        w.write(p.curve_ids, uint64_t(p.curve_count) * 4);
        w.write(p.layers, sizeof p.layers);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    destroy_players(ctx);
    const ages_result res = load_chunks(ctx, blob, size);
    if (res < 0) {
        // A pool slot without a player yet has a null entry; destroy_players skips it.
        destroy_players(ctx);
    }
    return res;
}

}  // namespace anim
}  // namespace ages
