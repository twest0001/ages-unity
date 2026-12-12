// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "vt" function table: validation, handles and records. The frame itself is
// in vt_frame.cpp.
#include "vt_internal.hpp"

namespace ages {
namespace vt {
namespace {

bool finite(double v) { return __builtin_isfinite(v); }
bool pow2(uint32_t v) { return v != 0 && (v & (v - 1u)) == 0; }

bool unit_axis(const ages_vec3& a)
{
    const float len2 = a.x * a.x + a.y * a.y + a.z * a.z;
    return len2 > 0.998f && len2 < 1.002f;   // false for NaN
}

bool orthogonal(const ages_vec3& a, const ages_vec3& b)
{
    const float d = a.x * b.x + a.y * b.y + a.z * b.z;
    return d > -1e-3f && d < 1e-3f;
}

bool valid_volume(const ages_vt_volume& v)
{
    for (int i = 0; i < 3; ++i)
        if (!finite(v.origin[i])) return false;
    const float sizes[3] = { v.size_u, v.size_v, v.size_up };
    for (float s : sizes)
        if (!(s > 0.0f) || !finite(s)) return false;
    return unit_axis(v.axis_u) && unit_axis(v.axis_v) && unit_axis(v.axis_up) && orthogonal(v.axis_u, v.axis_v) &&
           orthogonal(v.axis_u, v.axis_up) && orthogonal(v.axis_v, v.axis_up);
}

bool valid_box(const double* lo, const double* hi)
{
    if (!lo || !hi) return false;
    for (int i = 0; i < 3; ++i)
        if (!finite(lo[i]) || !finite(hi[i]) || !(lo[i] <= hi[i])) return false;
    return true;
}

// Versioned struct from the caller: large enough and of this version.
template <class T>
ages_result check_block(const T* in, uint32_t version)
{
    if (!in || in->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return in->version == version ? AGES_OK : AGES_ERR_VERSION;
}

}  // namespace

bool valid_pool_desc(const ages_vt_pool_desc& d)
{
    if (!pow2(d.tile_size) || d.tile_size < AGES_VT_MIN_TILE_SIZE || d.tile_size > AGES_VT_MAX_TILE_SIZE) return false;
    if ((d.tile_border & 1u) || d.tile_border > AGES_VT_MAX_TILE_BORDER) return false;
    if (d.layer_count < 1 || d.layer_count > AGES_VT_MAX_LAYERS) return false;
    if (d.width_in_pages < 2 || d.width_in_pages > AGES_VT_MAX_POOL_WIDTH) return false;
    for (uint32_t i = 0; i < d.layer_count; ++i) {
        if (d.layer_format[i] < AGES_VT_FORMAT_BGRA8 || d.layer_format[i] > AGES_VT_FORMAT_BC5) return false;
        if (d.layer_flags[i] & ~AGES_VT_LAYER_SRGB) return false;
    }
    return true;
}

ages_result check_texture_desc(const ages_vt_texture_desc& d, const ages_vt_pool_desc& pool)
{
    ages_vt_pool_desc layers = {};
    const ages_result r = ages_vt_epic_layers(d.material_type, 0, &layers);
    if (r != AGES_OK) return r;
    if (layers.layer_count != pool.layer_count) return AGES_ERR_INVALID_ARG;
    if (!pow2(d.width_in_pages) || d.width_in_pages > AGES_VT_MAX_SIZE_IN_PAGES) return AGES_ERR_INVALID_ARG;
    if (!pow2(d.height_in_pages) || d.height_in_pages > AGES_VT_MAX_SIZE_IN_PAGES) return AGES_ERR_INVALID_ARG;
    if (d.remove_low_mips > 5 || d.priority > AGES_VT_PRIORITY_HIGHEST) return AGES_ERR_INVALID_ARG;
    if (d.flags & ~(AGES_VT_TEXTURE_CONTINUOUS_UPDATE | AGES_VT_TEXTURE_CLEAR)) return AGES_ERR_INVALID_ARG;
    if (!valid_volume(d.volume)) return AGES_ERR_INVALID_ARG;
    // The locked coarsest level has to leave room in the pool.
    const uint32_t level = ages_vt_epic_max_level(d.width_in_pages, d.height_in_pages, d.remove_low_mips);
    const uint64_t span = 1u << level;
    const uint64_t roots = ((d.width_in_pages + span - 1u) >> level) * ((d.height_in_pages + span - 1u) >> level);
    const uint64_t slots = uint64_t(pool.width_in_pages) * pool.width_in_pages - 1u;
    return roots < slots ? AGES_OK : AGES_ERR_INVALID_ARG;
}

namespace {

// ---- pure functions ------------------------------------------------------------

ages_result AGES_CALL default_quality(ages_plugin_ctx* ctx, ages_vt_quality* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_vt_epic_default_quality(out);
    return AGES_OK;
}

ages_result AGES_CALL describe_rvt(ages_plugin_ctx* ctx, const ages_vt_rvt_settings* settings,
                                   const ages_vt_volume* volume, ages_vt_pool_desc* out_pool,
                                   ages_vt_texture_desc* out_texture)
{
    if (!ctx || !volume || !out_pool || !out_texture) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_block(settings, AGES_VT_RVT_SETTINGS_VERSION);
    if (r != AGES_OK) return r;
    if (!valid_volume(*volume)) return AGES_ERR_INVALID_ARG;
    return ages_vt_epic_describe_rvt(settings, volume, out_pool, out_texture);
}

// ---- contexts --------------------------------------------------------------------

ages_result AGES_CALL create(ages_plugin_ctx* ctx, ages_vt* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (ctx->context_ids.size() >= AGES_VT_MAX_CONTEXTS) return AGES_ERR_STATE;
    Context* c = ctx->host.create<Context>(ctx->host);
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    ages_vt_epic_default_quality(&c->quality);
    uint64_t id = AGES_NULL_ID;
    if (ages_vt_epic_requests_create(ctx->host.api(), &c->requests) == AGES_OK) id = ctx->context_ids.alloc();
    if (id == AGES_NULL_ID) {
        release_context(ctx->host, c);
        ctx->host.destroy(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->contexts[HandlePool::index(id)] = c;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL destroy(ages_plugin_ctx* ctx, ages_vt vt)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    ctx->contexts[HandlePool::index(vt.id)] = nullptr;
    ctx->context_ids.free(vt.id);
    release_context(ctx->host, c);
    ctx->host.destroy(c);
    return AGES_OK;
}

ages_result AGES_CALL set_quality(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_quality* quality)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_block(quality, AGES_VT_QUALITY_VERSION);
    if (r != AGES_OK) return r;
    c->quality = *quality;
    c->quality.size = sizeof(ages_vt_quality);
    ages_vt_epic_clamp_quality(&c->quality);
    return AGES_OK;
}

ages_result AGES_CALL get_quality(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_quality* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    *out = c->quality;
    return AGES_OK;
}

// ---- pools -------------------------------------------------------------------------

ages_result AGES_CALL pool_create(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_pool_desc* desc, ages_vt_pool* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    ages_result r = check_block(desc, AGES_VT_POOL_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (!valid_pool_desc(*desc)) return AGES_ERR_INVALID_ARG;
    if (c->pool_ids.size() >= AGES_VT_MAX_POOLS) return AGES_ERR_STATE;
    Pool record = {};
    r = init_pool(ctx->host, *desc, &record);
    if (r != AGES_OK) return r;
    const uint64_t id = c->pool_ids.alloc();
    if (id == AGES_NULL_ID) {
        ages_vt_epic_pool_destroy(record.pages);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c->pools[HandlePool::index(id)] = record;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL pool_destroy(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    Pool* p = c->pool(pool.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (p->texture_count) return AGES_ERR_STATE;
    ages_vt_epic_pool_destroy(p->pages);
    memset(p, 0, sizeof(*p));
    c->pool_ids.free(pool.id);
    return AGES_OK;
}

uint32_t visible_since(const Context* c)
{
    const uint32_t frame = uint32_t(c->frame);
    return frame > c->quality.page_free_threshold ? frame - c->quality.page_free_threshold : 0u;
}

ages_result AGES_CALL pool_info(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool, ages_vt_pool_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const Pool* p = c->pool(pool.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_block(out, AGES_VT_POOL_INFO_VERSION);
    if (r != AGES_OK) return r;
    ages_vt_pool_info info = {};
    info.size = sizeof(info);
    info.version = AGES_VT_POOL_INFO_VERSION;
    info.desc = p->desc;
    info.atlas_texels = p->desc.width_in_pages * (p->desc.tile_size + 2u * p->desc.tile_border);
    info.pages_total = ages_vt_epic_pool_num_slots(p->pages);
    info.pages_used = ages_vt_epic_pool_num_used(p->pages);
    info.pages_locked = ages_vt_epic_pool_num_locked(p->pages);
    info.pages_visible = ages_vt_epic_pool_num_visible(p->pages, visible_since(c));
    info.mip_bias = p->mip_bias;
    info.texture_count = p->texture_count;
    info.last_oversubscribed_frame = p->last_oversubscribed;
    *out = info;
    return AGES_OK;
}

// ---- textures ------------------------------------------------------------------------

ages_result AGES_CALL texture_create(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_texture_desc* desc,
                                     ages_vt_texture* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    ages_result r = check_block(desc, AGES_VT_TEXTURE_DESC_VERSION);
    if (r != AGES_OK) return r;
    const Pool* p = c->pool(desc->pool.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    r = check_texture_desc(*desc, p->desc);
    if (r != AGES_OK) return r;
    if (c->texture_ids.size() >= AGES_VT_MAX_TEXTURES) return AGES_ERR_STATE;
    const uint64_t id = c->texture_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    r = init_texture(c, *desc, HandlePool::index(id));
    if (r != AGES_OK) {
        c->texture_ids.free(id);
        return r;
    }
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL texture_destroy(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const int t = c->table_id(texture.id);
    if (t < 0) return AGES_ERR_INVALID_HANDLE;
    ages_vt_epic_evict_texture(&c->table[t], uint32_t(t));
    ages_vt_epic_map_destroy(c->table[t].map);
    Pool* p = c->pool(c->textures[t].pool_id);
    if (p) --p->texture_count;
    memset(&c->table[t], 0, sizeof(c->table[t]));
    memset(&c->textures[t], 0, sizeof(c->textures[t]));
    c->texture_ids.free(texture.id);
    return AGES_OK;
}

ages_result AGES_CALL texture_set_volume(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                         const ages_vt_volume* volume)
{
    if (!ctx || !volume) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const int t = c->table_id(texture.id);
    if (t < 0) return AGES_ERR_INVALID_HANDLE;
    if (!valid_volume(*volume)) return AGES_ERR_INVALID_ARG;
    c->textures[t].desc.volume = *volume;
    ages_vt_epic_evict_texture(&c->table[t], uint32_t(t));
    c->textures[t].table_ready = 0;
    return AGES_OK;
}

ages_result AGES_CALL texture_info(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                   ages_vt_texture_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const int t = c->table_id(texture.id);
    if (t < 0) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_block(out, AGES_VT_TEXTURE_INFO_VERSION);
    if (r != AGES_OK) return r;
    const ages_vt_epic_texture& e = c->table[t];
    ages_vt_texture_info info = {};
    info.size = sizeof(info);
    info.version = AGES_VT_TEXTURE_INFO_VERSION;
    info.desc = c->textures[t].desc;
    info.table_id = uint32_t(t);
    info.max_level = e.max_level;
    info.page_table_width = e.width_in_pages;
    info.page_table_height = e.height_in_pages;
    info.page_table_mips = e.max_level + 1u;
    info.flags = e.root_mapped ? AGES_VT_TEXTURE_ROOT_MAPPED : 0u;
    const uint32_t slots = ages_vt_epic_pool_num_slots(e.pool);
    for (uint32_t i = 1; i <= slots; ++i) {
        ages_vt_epic_slot s;
        ages_vt_epic_pool_get(e.pool, i, &s);
        if (!(s.flags & AGES_VT_EPIC_SLOT_USED) || s.owner != uint32_t(t)) continue;
        ++info.resident_pages;
        if (s.flags & AGES_VT_EPIC_SLOT_LOCKED) ++info.locked_pages;
    }
    *out = info;
    return AGES_OK;
}

// ---- requests ------------------------------------------------------------------------

ages_result AGES_CALL submit_feedback(ages_plugin_ctx* ctx, ages_vt vt, const uint32_t* words, uint32_t count,
                                      uint64_t frame_rendered)
{
    if (!ctx || (count && !words)) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    // Invalid words are counted again by the next update's statistics.
    c->invalid_words += ages_vt_epic_requests_add_words(c->requests, c->table, words, count, frame_rendered);
    return AGES_OK;
}

ages_result AGES_CALL request_region(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture, const double* aabb_min,
                                     const double* aabb_max, uint32_t level)
{
    if (!ctx || !valid_box(aabb_min, aabb_max)) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const int t = c->table_id(texture.id);
    if (t < 0) return AGES_ERR_INVALID_HANDLE;
    const ages_vt_epic_texture& e = c->table[t];
    const uint32_t tile = c->pool(c->textures[t].pool_id)->desc.tile_size;
    uint32_t texels[4];
    if (!ages_vt_epic_box_to_texels(&c->textures[t].desc, tile, aabb_min, aabb_max, texels)) return AGES_OK;
    const uint32_t x0 = texels[0] / tile, y0 = texels[1] / tile;
    const uint32_t x1 = (texels[2] - 1u) / tile, y1 = (texels[3] - 1u) / tile;
    if (level > e.max_level) level = e.max_level;
    // Coarsest first, so that they fit if the list fills up.
    for (uint32_t l = e.max_level + 1u; l-- > level;) {
        for (uint32_t y = y0 >> l; y <= y1 >> l; ++y) {
            for (uint32_t x = x0 >> l; x <= x1 >> l; ++x) {
                const ages_result r = ages_vt_epic_requests_add(c->requests, uint32_t(t), x, y, l, 1);
                if (r != AGES_OK) return r;
            }
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL invalidate(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture, const double* aabb_min,
                                 const double* aabb_max, uint32_t priority)
{
    if (!ctx || !valid_box(aabb_min, aabb_max) || priority > AGES_VT_INVALIDATE_HIGH) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const int t = c->table_id(texture.id);
    if (t < 0) return AGES_ERR_INVALID_HANDLE;
    const ages_vt_pool_desc& pool = c->pool(c->textures[t].pool_id)->desc;
    uint32_t texels[4];
    if (ages_vt_epic_box_to_texels(&c->textures[t].desc, pool.tile_size, aabb_min, aabb_max, texels))
        ages_vt_epic_invalidate(&c->table[t], uint32_t(t), uint32_t(c->frame), AGES_VT_EPIC_KEEP_DIRTY_FRAMES,
                                pool.tile_size, pool.tile_border, texels, priority);
    return AGES_OK;
}

ages_result AGES_CALL flush(ages_plugin_ctx* ctx, ages_vt vt)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t) {
        if (!c->table[t].map) continue;
        ages_vt_epic_evict_texture(&c->table[t], t);
        c->textures[t].table_ready = 0;
    }
    c->full_refresh = 1;
    return AGES_OK;
}

ages_result AGES_CALL debug_pool_pages(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool, ages_vt_debug_page* out,
                                       uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const Pool* p = c->pool(pool.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const uint32_t used = ages_vt_epic_pool_num_used(p->pages);
    *out_count = used;
    if (capacity < used) return AGES_ERR_BUFFER_TOO_SMALL;
    const uint32_t slots = ages_vt_epic_pool_num_slots(p->pages);
    uint32_t n = 0;
    for (uint32_t i = 1; i <= slots && n < used; ++i) {
        ages_vt_epic_slot s;
        ages_vt_epic_pool_get(p->pages, i, &s);
        if (!(s.flags & AGES_VT_EPIC_SLOT_USED)) continue;
        ages_vt_debug_page& d = out[n++];
        memset(&d, 0, sizeof(d));
        d.texture.id = c->texture_ids.id_of_index(s.owner);
        d.slot = i;
        d.level = s.level;
        d.vaddress = s.vaddress;
        d.age_frames = uint32_t(c->frame) - s.last_frame;
        d.flags = (s.flags & AGES_VT_EPIC_SLOT_LOCKED) ? AGES_VT_DEBUG_PAGE_LOCKED : 0u;
    }
    return AGES_OK;
}

}  // namespace

void release_context(Host host, Context* c)
{
    (void)host;
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t) {
        ages_vt_epic_map_destroy(c->table[t].map);
        memset(&c->table[t], 0, sizeof(c->table[t]));
    }
    for (uint32_t i = 0; i < AGES_VT_MAX_POOLS; ++i) {
        ages_vt_epic_pool_destroy(c->pools[i].pages);
        memset(&c->pools[i], 0, sizeof(c->pools[i]));
    }
    ages_vt_epic_requests_destroy(c->requests);
    c->requests = nullptr;
}

ages_result init_pool(Host host, const ages_vt_pool_desc& desc, Pool* out)
{
    memset(out, 0, sizeof(*out));
    const ages_result r =
        ages_vt_epic_pool_create(host.api(), desc.width_in_pages * desc.width_in_pages, &out->pages);
    if (r != AGES_OK) return r;
    out->desc = desc;
    out->desc.size = sizeof(ages_vt_pool_desc);
    for (uint32_t i = desc.layer_count; i < AGES_VT_MAX_LAYERS; ++i) {
        out->desc.layer_format[i] = AGES_VT_FORMAT_NONE;
        out->desc.layer_flags[i] = 0;
    }
    return AGES_OK;
}

ages_result init_texture(Context* c, const ages_vt_texture_desc& desc, uint32_t table_id)
{
    Pool* p = c->pool(desc.pool.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    ages_vt_epic_texture e = {};
    e.pool = p->pages;
    e.width_in_pages = desc.width_in_pages;
    e.height_in_pages = desc.height_in_pages;
    e.max_level = ages_vt_epic_max_level(desc.width_in_pages, desc.height_in_pages, desc.remove_low_mips);
    e.priority = desc.priority;
    e.flags = desc.flags;
    e.pool_width = p->desc.width_in_pages;
    // Feedback rendered before this id named this texture is ignored.
    e.created_frame = c->updated ? c->frame + 1u : 0u;
    const ages_result r = ages_vt_epic_map_create(c->host.api(), e.width_in_pages, e.height_in_pages,
                                                  e.max_level, &e.map);
    if (r != AGES_OK) return r;
    c->table[table_id] = e;
    c->textures[table_id].desc = desc;
    c->textures[table_id].desc.size = sizeof(ages_vt_texture_desc);
    c->textures[table_id].pool_id = desc.pool.id;
    c->textures[table_id].table_ready = 0;
    ++p->texture_count;
    return AGES_OK;
}

const ages_vt_api kApi = {
    sizeof(ages_vt_api), AGES_VT_API_MINOR,
    default_quality, describe_rvt,
    create, destroy, set_quality, get_quality,
    pool_create, pool_destroy, pool_info,
    texture_create, texture_destroy, texture_set_volume, texture_info,
    submit_feedback, request_region, invalidate, flush, update, pages_discard, debug_pool_pages,
};

}  // namespace vt
}  // namespace ages
