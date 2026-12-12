// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob of the "vt" plugin (docs/systems/vt/DESIGN.md section 7). The page
// atlases and page tables are engine textures and survive a hot swap, so the
// blob keeps residency: pool slots are saved, page maps are rebuilt from them.
//
//   VTCX  context handles; per context: quality, counters, pool and texture handles
//   VTPO  per context, per live pool: description, residency, used slots
//   VTTX  per context, per live texture: description and update state
//
// Feedback that no update has processed yet is not saved.
#include "vt_internal.hpp"
#include "ages/core/blob.hpp"

namespace ages {
namespace vt {
namespace {

constexpr uint32_t kChunkContexts = AGES_FOURCC('V', 'T', 'C', 'X');
constexpr uint32_t kChunkPools = AGES_FOURCC('V', 'T', 'P', 'O');
constexpr uint32_t kChunkTextures = AGES_FOURCC('V', 'T', 'T', 'X');
constexpr uint32_t kChunkVersion = 1;

ages_result corrupt() { return AGES_ERR_CORRUPT_DATA; }

#define GET(field)                                   \
    do {                                             \
        const ages_result get_result = r.get(&(field)); \
        if (get_result != AGES_OK) return get_result; \
    } while (0)

// Every struct written whole has explicit padding only.
static_assert(sizeof(ages_vt_quality) == 72, "quality layout");
static_assert(sizeof(ages_vt_pool_desc) == 48, "pool desc layout");
static_assert(sizeof(ages_vt_texture_desc) == 112, "texture desc layout");
static_assert(sizeof(ages_vt_epic_slot) == 20, "slot layout");

void release_all(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < AGES_VT_MAX_CONTEXTS; ++i) {
        Context* c = ctx->contexts[i];
        if (!c) continue;
        release_context(ctx->host, c);
        ctx->host.destroy(c);
        ctx->contexts[i] = nullptr;
    }
    ctx->context_ids.clear();
}

bool quality_ok(const ages_vt_quality& q)
{
    const float values[6] = { q.residency_lower_bound, q.residency_upper_bound, q.residency_locked_upper_bound,
                              q.residency_adjustment_rate, q.residency_max_mip_bias, q.mip_bias };
    for (float v : values)
        if (!__builtin_isfinite(v)) return false;
    if (q.size != sizeof(ages_vt_quality) || q.version != AGES_VT_QUALITY_VERSION) return false;
    // A saved block was clamped, and clamping is idempotent.
    ages_vt_quality clamped = q;
    ages_vt_epic_clamp_quality(&clamped);
    return memcmp(&clamped, &q, sizeof(q)) == 0;
}

// ---- save --------------------------------------------------------------------

void save_contexts(BlobWriter& w, const ages_plugin_ctx* ctx)
{
    w.begin_chunk(kChunkContexts, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->context_ids.save(w);
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        const Context* c = ctx->contexts[ctx->context_ids.index_at(i)];
        ages_vt_quality quality = c->quality;
        quality._pad0 = 0;
        w.put(quality);
        w.put(c->frame);
        w.put(c->updated);
        w.put(c->serial);
        w.put(c->invalid_words);
        c->pool_ids.save(w);
        c->texture_ids.save(w);
    }
    w.end_chunk();
}

void save_pools(BlobWriter& w, const ages_plugin_ctx* ctx)
{
    w.begin_chunk(kChunkPools, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        const Context* c = ctx->contexts[ctx->context_ids.index_at(i)];
        for (uint32_t j = 0; j < c->pool_ids.size(); ++j) {
            const Pool& p = c->pools[c->pool_ids.index_at(j)];
            w.put(p.desc);
            w.put(p.mip_bias);
            w.put(p.last_oversubscribed);
            const uint32_t used = ages_vt_epic_pool_num_used(p.pages);
            w.put(used);
            const uint32_t slots = ages_vt_epic_pool_num_slots(p.pages);
            for (uint32_t slot = 1; slot <= slots; ++slot) {
                ages_vt_epic_slot s;
                ages_vt_epic_pool_get(p.pages, slot, &s);
                if (!(s.flags & AGES_VT_EPIC_SLOT_USED)) continue;
                w.put(slot);
                w.put(s);
            }
        }
    }
    w.end_chunk();
}

void save_textures(BlobWriter& w, const ages_plugin_ctx* ctx)
{
    w.begin_chunk(kChunkTextures, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        const Context* c = ctx->contexts[ctx->context_ids.index_at(i)];
        for (uint32_t j = 0; j < c->texture_ids.size(); ++j) {
            const uint32_t t = c->texture_ids.index_at(j);
            const ages_vt_epic_texture& e = c->table[t];
            w.put(c->textures[t].desc);
            w.put(c->textures[t].table_ready);
            w.put(e.root_mapped);
            w.put(e.continuous_cursor);
            w.put(e.created_frame);
        }
    }
    w.end_chunk();
}

// ---- load --------------------------------------------------------------------

ages_result load_contexts(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result res = ctx->context_ids.load(r);
    if (res != AGES_OK) return res;
    if (ctx->context_ids.slot_count() > AGES_VT_MAX_CONTEXTS) return corrupt();
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        Context* c = ctx->host.create<Context>(ctx->host);
        if (!c) return AGES_ERR_OUT_OF_MEMORY;
        ctx->contexts[ctx->context_ids.index_at(i)] = c;
        res = ages_vt_epic_requests_create(ctx->host.api(), &c->requests);
        if (res != AGES_OK) return res;
        GET(c->quality);
        GET(c->frame);
        GET(c->updated);
        GET(c->serial);
        GET(c->invalid_words);
        if (!quality_ok(c->quality) || c->updated > 1) return corrupt();
        res = c->pool_ids.load(r);
        if (res != AGES_OK) return res;
        res = c->texture_ids.load(r);
        if (res != AGES_OK) return res;
        if (c->pool_ids.slot_count() > AGES_VT_MAX_POOLS || c->texture_ids.slot_count() > AGES_VT_MAX_TEXTURES)
            return corrupt();
        c->full_refresh = 1;
    }
    return r.remaining() == 0 ? AGES_OK : corrupt();
}

ages_result load_pool(Host host, BlobReader& r, Pool* out)
{
    ages_vt_pool_desc desc;
    GET(desc);
    if (desc.size != sizeof(desc) || desc.version != AGES_VT_POOL_DESC_VERSION || !valid_pool_desc(desc))
        return corrupt();
    ages_result res = init_pool(host, desc, out);
    if (res != AGES_OK) return res;
    GET(out->mip_bias);
    GET(out->last_oversubscribed);
    if (!(out->mip_bias >= 0.0f && out->mip_bias <= 64.0f)) return corrupt();
    uint32_t used = 0;
    GET(used);
    if (used > ages_vt_epic_pool_num_slots(out->pages)) return corrupt();
    for (uint32_t i = 0; i < used; ++i) {
        uint32_t slot = 0;
        ages_vt_epic_slot s;
        GET(slot);
        GET(s);
        if (s.owner >= AGES_VT_MAX_TEXTURES) return corrupt();
        res = ages_vt_epic_pool_restore(out->pages, slot, &s);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

ages_result load_pools(ages_plugin_ctx* ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        Context* c = ctx->contexts[ctx->context_ids.index_at(i)];
        for (uint32_t j = 0; j < c->pool_ids.size(); ++j) {
            const ages_result res = load_pool(ctx->host, r, &c->pools[c->pool_ids.index_at(j)]);
            if (res != AGES_OK) return res;
        }
    }
    return r.remaining() == 0 ? AGES_OK : corrupt();
}

ages_result load_textures(ages_plugin_ctx* ctx, BlobReader& r)
{
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        Context* c = ctx->contexts[ctx->context_ids.index_at(i)];
        for (uint32_t j = 0; j < c->texture_ids.size(); ++j) {
            const uint32_t t = c->texture_ids.index_at(j);
            ages_vt_texture_desc desc;
            uint32_t table_ready = 0, root_mapped = 0, cursor = 0;
            uint64_t created_frame = 0;
            GET(desc);
            GET(table_ready);
            GET(root_mapped);
            GET(cursor);
            GET(created_frame);
            const Pool* p = c->pool(desc.pool.id);
            if (!p || desc.size != sizeof(desc) || desc.version != AGES_VT_TEXTURE_DESC_VERSION ||
                table_ready > 1 || root_mapped > 1 || check_texture_desc(desc, p->desc) != AGES_OK)
                return corrupt();
            const ages_result res = init_texture(c, desc, t);
            if (res != AGES_OK) return res;
            c->textures[t].table_ready = table_ready;
            c->table[t].root_mapped = root_mapped;
            c->table[t].continuous_cursor = cursor;
            c->table[t].created_frame = created_frame;
        }
    }
    return r.remaining() == 0 ? AGES_OK : corrupt();
}

// Puts every resident page back into its texture's page map.
ages_result rebuild_maps(Context* c)
{
    for (uint32_t i = 0; i < AGES_VT_MAX_POOLS; ++i) {
        const Pool& p = c->pools[i];
        if (!p.pages) continue;
        const uint32_t slots = ages_vt_epic_pool_num_slots(p.pages);
        for (uint32_t slot = 1; slot <= slots; ++slot) {
            ages_vt_epic_slot s;
            ages_vt_epic_pool_get(p.pages, slot, &s);
            if (!(s.flags & AGES_VT_EPIC_SLOT_USED)) continue;
            ages_vt_epic_texture& e = c->table[s.owner];
            if (!e.map || e.pool != p.pages || s.level > e.max_level) return corrupt();
            if ((s.vaddress & ((1u << (2u * s.level)) - 1u)) != 0 ||
                ages_vt_epic_compact_bits(s.vaddress) >= e.width_in_pages ||
                ages_vt_epic_compact_bits(s.vaddress >> 1) >= e.height_in_pages)
                return corrupt();
            const uint32_t ptile = (slot % e.pool_width) | ((slot / e.pool_width) << 8);
            const ages_result res = ages_vt_epic_map_set(e.map, s.vaddress, s.level, ptile);
            if (res != AGES_OK) return res;
        }
    }
    // "Root mapped" stops the update from loading roots, so it has to be true.
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t) {
        const ages_vt_epic_texture& e = c->table[t];
        if (!e.map || !e.root_mapped) continue;
        const uint32_t span = 1u << e.max_level;
        for (uint32_t y = 0; y < e.height_in_pages; y += span) {
            for (uint32_t x = 0; x < e.width_in_pages; x += span) {
                const uint32_t slot =
                    ages_vt_epic_pool_find(e.pool, t, ages_vt_epic_morton(x, y), e.max_level);
                if (slot == AGES_VT_EPIC_NONE) return corrupt();
                ages_vt_epic_slot s;
                ages_vt_epic_pool_get(e.pool, slot, &s);
                if (!(s.flags & AGES_VT_EPIC_SLOT_LOCKED)) return corrupt();
            }
        }
    }
    // The engine's tables hold the same content; rewrite them whole anyway.
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t)
        if (c->table[t].map) ages_vt_epic_map_mark_all(c->table[t].map);
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    // The three chunks, in the order they are written.
    uint32_t next = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t index = chunk.tag == kChunkContexts ? 0u
                             : chunk.tag == kChunkPools    ? 1u
                             : chunk.tag == kChunkTextures ? 2u
                                                           : 3u;
        if (index == 3u) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return corrupt();
            continue;
        }
        if (chunk.version != kChunkVersion || index != next) return corrupt();
        ++next;
        const ages_result res = index == 0u   ? load_contexts(ctx, r)
                                : index == 1u ? load_pools(ctx, r)
                                              : load_textures(ctx, r);
        if (res != AGES_OK) return res;
    }
    if (next != 3u) return corrupt();
    for (uint32_t i = 0; i < ctx->context_ids.size(); ++i) {
        const ages_result res = rebuild_maps(ctx->contexts[ctx->context_ids.index_at(i)]);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

#undef GET

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "vt", AGES_VT_STATE_SCHEMA);
    save_contexts(w, ctx);
    save_pools(w, ctx);
    save_textures(w, ctx);
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "vt");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_VT_STATE_SCHEMA) return AGES_ERR_VERSION;
    release_all(ctx);
    res = load_all(ctx, r);
    if (res != AGES_OK) release_all(ctx);
    return res;
}

}  // namespace vt
}  // namespace ages
