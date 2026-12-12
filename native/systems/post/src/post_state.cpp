// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: POSQ (quality) then POSV (views). All records are explicit
// fields. The blob is untrusted. After a load a newer library prepares the bokeh
// LUT and bloom kernel again (DESIGN section 6): View::reprepare, which is not
// saved, so the loaded state equals the saved one and a swap to the same library
// changes nothing.
#include "post_internal.hpp"

namespace ages {
namespace post {
namespace {

constexpr uint32_t kChunkQuality = AGES_FOURCC('P', 'O', 'S', 'Q');
constexpr uint32_t kChunkViews = AGES_FOURCC('P', 'O', 'S', 'V');
constexpr uint32_t kChunkVersion = 1;

bool finite(float v) { return __builtin_isfinite(v); }

ages_result load_quality(BlobReader& r, ages_post_quality* q)
{
    if (r.get(q) != AGES_OK || r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
    if (q->size != sizeof(*q) || q->version != AGES_POST_QUALITY_VERSION || !finite(q->dof_max_coc_percent))
        return AGES_ERR_CORRUPT_DATA;
    ages_post_quality clamped = *q;
    post_core_clamp_quality(&clamped);
    return memcmp(&clamped, q, sizeof(*q)) == 0 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result load_views(BlobReader& r, ages_plugin_ctx* ctx)
{
    const ages_result res = ctx->views.load(r);
    if (res != AGES_OK) return res;
    if (ctx->views.slot_count() > AGES_POST_MAX_VIEWS) return AGES_ERR_CORRUPT_DATA;
    if (!ctx->view_data.resize(ctx->views.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        View& v = ctx->view_data[ctx->views.index_at(i)];
        if (r.get(&v.desc) != AGES_OK || r.get(&v.core) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
        if (v.desc.size != sizeof(v.desc) || v.desc.version != AGES_POST_VIEW_DESC_VERSION || v.desc.flags != 0 ||
            v.desc._pad0 != 0 || v.core.history_valid > 1 || v.core._pad0 != 0 || !finite(v.core.exposure) ||
            v.core.exposure < 0.0f || !finite(v.core.exposure_ev100))
            return AGES_ERR_CORRUPT_DATA;
        v.reprepare = AGES_POST_DIRTY_BOKEH_LUT | AGES_POST_DIRTY_BLOOM_KERNEL;
    }
    return r.remaining() == 0 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kChunkQuality ? 1u : chunk.tag == kChunkViews ? 2u : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kChunkVersion || (seen & bit)) return AGES_ERR_CORRUPT_DATA;
        seen |= bit;
        const ages_result res = bit == 1u ? load_quality(r, &ctx->quality) : load_views(r, ctx);
        if (res != AGES_OK) return res;
    }
    return seen == 3u ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "post", AGES_POST_STATE_SCHEMA);
    w.begin_chunk(kChunkQuality, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(ctx->quality);
    w.end_chunk();
    w.begin_chunk(kChunkViews, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->views.save(w);
    for (uint32_t i = 0; i < ctx->views.size(); ++i) {
        const View& v = ctx->view_data[ctx->views.index_at(i)];
        w.put(v.desc);
        w.put(v.core);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->views.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "post");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_POST_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state(); // leave the context valid and empty
    return res;
}

}  // namespace post
}  // namespace ages
