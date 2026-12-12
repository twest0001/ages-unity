// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: SSLP (profiles), SSLV (views). Fields are written one by one; the
// parameter blocks are all 4-byte fields (no padding) and go as they are. The
// blob is untrusted: loaded blocks pass the same validation as the setters.
#include "sslight_internal.hpp"

namespace ages {
namespace sslight {
namespace {

constexpr uint32_t kChunkProfiles = AGES_FOURCC('S', 'S', 'L', 'P');
constexpr uint32_t kChunkViews = AGES_FOURCC('S', 'S', 'L', 'V');
constexpr uint32_t kChunkVersion = 1;

#define GET(x)                                                \
    do {                                                      \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

void save_view(BlobWriter& w, const View& v)
{
    w.put(v.desc.user);
    w.put(v.settings);
    w.put(v.frames_built);
    w.put(v.history_flags);
    w.put(v.prev_cr_to_view);
    w.put(v.prev_view_to_clip);
    w.put(v.prev_camera);
    w.put(v.prev_jitter);
    w.put(v.prev_pre_exposure);
    w.put(v.sizes);
    // profile_version_seen is not kept: the host re-uploads after a swap.
}

ages_result load_view(BlobReader& r, View* v)
{
    ages_sslight_settings settings;
    v->desc.size = sizeof(v->desc);
    v->desc.version = AGES_SSLIGHT_VIEW_DESC_VERSION;
    GET(v->desc.user);
    GET(settings);
    GET(v->frames_built);
    GET(v->history_flags);
    GET(v->prev_cr_to_view);
    GET(v->prev_view_to_clip);
    GET(v->prev_camera);
    GET(v->prev_jitter);
    GET(v->prev_pre_exposure);
    GET(v->sizes);
    if (accept_settings(&settings, &v->settings) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    if (!finite_all(v->prev_cr_to_view, 16) || !finite_all(v->prev_view_to_clip, 16) ||
        !finite_all(v->prev_jitter, 2) || !finite_f(v->prev_pre_exposure) || !(v->prev_pre_exposure > 0.0f))
        return AGES_ERR_CORRUPT_DATA;
    for (int i = 0; i < 3; ++i)
        if (!__builtin_isfinite(v->prev_camera[i])) return AGES_ERR_CORRUPT_DATA;
    v->history_flags &= AGES_SSLIGHT_HISTORY_AO | AGES_SSLIGHT_HISTORY_COLOR | AGES_SSLIGHT_HISTORY_SSR;
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kChunkProfiles ? 1u : chunk.tag == kChunkViews ? 2u : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kChunkVersion || (seen & bit)) return AGES_ERR_CORRUPT_DATA;
        seen |= bit;

        HandlePool& pool = bit == 1u ? ctx->profiles : ctx->views;
        const uint32_t max_slots = bit == 1u ? AGES_SSLIGHT_MAX_PROFILES : AGES_SSLIGHT_MAX_VIEWS;
        ages_result res = pool.load(r);
        if (res != AGES_OK) return res;
        if (pool.slot_count() > max_slots) return AGES_ERR_CORRUPT_DATA;
        if (bit == 1u ? !ctx->profile_data.resize(pool.slot_count()) : !ctx->view_data.resize(pool.slot_count()))
            return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < pool.size(); ++i) {
            const uint32_t index = pool.index_at(i);
            if (bit == 1u) {
                ages_sslight_profile_desc p;
                GET(p);
                if (accept_profile(&p, &ctx->profile_data[index]) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
            } else {
                res = load_view(r, &ctx->view_data[index]);
                if (res != AGES_OK) return res;
            }
        }
        if (r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
    }
    return seen == 3u ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "sslight", AGES_SSLIGHT_STATE_SCHEMA);

    w.begin_chunk(kChunkProfiles, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->profiles.save(w);
    for (uint32_t i = 0; i < ctx->profiles.size(); ++i) w.put(ctx->profile_data[ctx->profiles.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kChunkViews, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->views.save(w);
    for (uint32_t i = 0; i < ctx->views.size(); ++i) save_view(w, ctx->view_data[ctx->views.index_at(i)]);
    w.end_chunk();

    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->views.size() || ctx->profiles.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "sslight");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_SSLIGHT_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state();  // leave the context valid and empty
    return res;
}

}  // namespace sslight
}  // namespace ages
