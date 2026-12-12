// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Assets and instances.
#include "terrain_core.hpp"

#include "ages/core/dmath.hpp"

#include <string.h>

namespace ages::terrain {
namespace {

bool valid_layout(const ages_terrain_layout& l)
{
    const uint32_t v = l.subsection_verts;
    if (l.components_x < 1u || l.components_x > AGES_TERRAIN_MAX_COMPONENTS_SIDE) return false;
    if (l.components_y < 1u || l.components_y > AGES_TERRAIN_MAX_COMPONENTS_SIDE) return false;
    if (l.subsections < 1u || l.subsections > 2u) return false;
    if (v < AGES_TERRAIN_MIN_SUBSECTION_VERTS || v > AGES_TERRAIN_MAX_SUBSECTION_VERTS || (v & (v - 1u))) return false;
    if (uint64_t(l.components_x) * l.subsections * v > AGES_TERRAIN_MAX_ATLAS_SIDE) return false;
    if (uint64_t(l.components_y) * l.subsections * v > AGES_TERRAIN_MAX_ATLAS_SIDE) return false;
    return finite_f(l.spacing_right) && l.spacing_right > 0.0f && finite_f(l.spacing_forward) && l.spacing_forward > 0.0f
        && finite_f(l.height_step) && l.height_step > 0.0f;
}

bool valid_lod(const ages_terrain_lod_settings& s)
{
    return finite_f(s.lod0_screen_size) && s.lod0_screen_size > 0.0f && finite_f(s.lod0_distribution)
        && finite_f(s.lod_distribution) && finite_f(s.lod_blend_range) && s.lod_blend_range > 0.0f
        && s.lod_blend_range <= 1.0f;
}

template <class T>
bool tight(const ages_cview& v, uint64_t count)
{
    return v.data && v.count == count && v.stride == sizeof(T);
}

uint32_t asset_slot(ages_plugin_ctx* ctx, uint64_t id)
{
    for (uint32_t i = 0; i < AGES_TERRAIN_MAX_ASSETS; ++i)
        if (ctx->core->assets[i] && ctx->core->assets[i]->id == id) return i;
    return AGES_TERRAIN_MAX_ASSETS;
}

void point_grid_at_asset(Terrain& t, const Asset& a)
{
    t.grid.heights = a.heights.data();
    t.grid.weights = a.weights.data();
    t.grid.visibility = a.visibility.empty() ? nullptr : a.visibility.data();
}

} // namespace

ages_result AGES_CALL a_default_terrain_desc(ages_plugin_ctx* ctx, ages_terrain_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_TERRAIN_DESC_VERSION;
    out->lod.lod0_screen_size = 0.5f;
    out->lod.lod0_distribution = 1.25f;
    out->lod.lod_distribution = 3.0f;
    out->lod.lod_blend_range = 0.1f;
    out->lod.forced_lod = -1;
    out->lod.max_lod = -1;
    return AGES_OK;
}

ages_result AGES_CALL a_asset_register(ages_plugin_ctx* ctx, uint64_t id, const ages_terrain_asset_desc* d)
{
    if (!ctx || !d || id == 0 || d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_TERRAIN_ASSET_DESC_VERSION) return AGES_ERR_VERSION;
    if (!valid_layout(d->layout) || d->layer_count > AGES_TERRAIN_MAX_LAYERS) return AGES_ERR_INVALID_ARG;
    const uint64_t samples = sample_count(d->layout);
    const uint64_t weight_bytes = samples * d->layer_count;
    // ages::Array sizes are 32 bit.
    if (samples > 0x7FFFFFFFu || weight_bytes > 0x7FFFFFFFu) return AGES_ERR_UNSUPPORTED;
    if (!tight<uint16_t>(d->heights, samples)) return AGES_ERR_INVALID_ARG;
    if (d->weights.count != 0 && !tight<uint8_t>(d->weights, weight_bytes)) return AGES_ERR_INVALID_ARG;
    if (d->visibility.count != 0 && !tight<uint8_t>(d->visibility, samples)) return AGES_ERR_INVALID_ARG;

    uint32_t slot = asset_slot(ctx, id);
    Asset* old = slot < AGES_TERRAIN_MAX_ASSETS ? ctx->core->assets[slot] : nullptr;
    if (old && old->refs) return AGES_ERR_STATE;
    if (!old) {
        for (slot = 0; slot < AGES_TERRAIN_MAX_ASSETS && ctx->core->assets[slot]; ++slot) {}
        if (slot == AGES_TERRAIN_MAX_ASSETS) return AGES_ERR_STATE;
    }

    Asset* a = ctx->host.create<Asset>();
    if (!a) return AGES_ERR_OUT_OF_MEMORY;
    a->id = id;
    a->layout = d->layout;
    a->layout._pad0 = 0;
    a->layer_count = d->layer_count;
    a->heights.init(ctx->host, AGES_MEM_ASSET);
    a->weights.init(ctx->host, AGES_MEM_ASSET);
    a->visibility.init(ctx->host, AGES_MEM_ASSET);
    bool ok = a->heights.resize(uint32_t(samples)) && a->weights.resize(uint32_t(weight_bytes))
           && (d->visibility.count == 0 || a->visibility.resize(uint32_t(samples)));
    if (!ok) {
        ctx->host.destroy(a);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memcpy(a->heights.data(), d->heights.data, samples * sizeof(uint16_t));
    if (weight_bytes) {
        if (d->weights.count) {
            memcpy(a->weights.data(), d->weights.data, weight_bytes);
        } else { // layer 0 everywhere
            memset(a->weights.data(), 0, weight_bytes);
            memset(a->weights.data(), 255, samples);
        }
    }
    if (d->visibility.count) memcpy(a->visibility.data(), d->visibility.data, samples);
    ctx->host.destroy(old);
    ctx->core->assets[slot] = a;
    return AGES_OK;
}

ages_result AGES_CALL a_asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx || id == 0) return AGES_ERR_INVALID_ARG;
    const uint32_t slot = asset_slot(ctx, id);
    if (slot == AGES_TERRAIN_MAX_ASSETS) return AGES_ERR_NOT_FOUND;
    if (ctx->core->assets[slot]->refs) return AGES_ERR_STATE;
    ctx->host.destroy(ctx->core->assets[slot]);
    ctx->core->assets[slot] = nullptr;
    return AGES_OK;
}

ages_result AGES_CALL a_terrain_create(ages_plugin_ctx* ctx, const ages_terrain_desc* desc, ages_terrain_inst* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_TERRAIN_DESC_VERSION) return AGES_ERR_VERSION;
    const uint64_t id = ctx->terrain_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result r = create_instance(ctx, id, *desc);
    if (r != AGES_OK) {
        ctx->terrain_ids.free(id);
        return r;
    }
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL a_terrain_destroy(ages_plugin_ctx* ctx, ages_terrain_inst handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!find_terrain(ctx, handle)) return AGES_ERR_INVALID_HANDLE;
    destroy_instance(ctx, HandlePool::index(handle.id));
    ctx->terrain_ids.free(handle.id);
    return AGES_OK;
}

ages_result AGES_CALL a_terrain_info(ages_plugin_ctx* ctx, ages_terrain_inst handle, ages_terrain_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_TERRAIN_INFO_VERSION) return AGES_ERR_VERSION;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    out->layout = t->grid.layout;
    out->layer_count = t->grid.layer_count;
    out->lod_count = t->grid.lod_count;
    out->grid_x = t->grid.grid_x;
    out->grid_y = t->grid.grid_y;
    out->atlas_x = t->grid.layout.components_x * t->grid.layout.subsections * t->grid.layout.subsection_verts;
    out->atlas_y = t->grid.layout.components_y * t->grid.layout.subsections * t->grid.layout.subsection_verts;
    out->asset_id = t->asset_id;
    out->origin = t->origin;
    out->min_height = t->component_range[0].min_height;
    out->max_height = t->component_range[0].max_height;
    for (uint32_t i = 1; i < t->component_range.size(); ++i) {
        const ComponentRange& c = t->component_range[i];
        if (c.min_height < out->min_height) out->min_height = c.min_height;
        if (c.max_height > out->max_height) out->max_height = c.max_height;
    }
    out->content_version = t->content_version;
    return AGES_OK;
}

ages_result AGES_CALL a_set_origin(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_vec3* origin)
{
    if (!ctx || !origin || !finite_v(*origin)) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    t->origin = *origin;
    return AGES_OK;
}

ages_result AGES_CALL a_set_lod_settings(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_lod_settings* lod)
{
    if (!ctx || !lod || !valid_lod(*lod)) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    t->lod = *lod;
    return AGES_OK;
}

ages_result AGES_CALL a_set_layers(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_layer_desc* layers,
                                 uint32_t count)
{
    if (!ctx || (!layers && count)) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    if (count != t->grid.layer_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        t->layers[i] = layers[i];
        t->layers[i]._pad0 = 0;
    }
    return AGES_OK;
}

ages_result AGES_CALL a_component_bounds(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_view* out)
{
    if (!ctx || !out || !out->data || out->stride != sizeof(ages_terrain_component_bounds)) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const uint32_t count = component_count(t->grid);
    if (out->count < count) return AGES_ERR_BUFFER_TOO_SMALL;
    const float w = float(t->grid.quads_per_component) * t->grid.layout.spacing_right;
    const float d = float(t->grid.quads_per_component) * t->grid.layout.spacing_forward;
    ages_terrain_component_bounds* dst = static_cast<ages_terrain_component_bounds*>(out->data);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t x = i % t->grid.layout.components_x, y = i / t->grid.layout.components_x;
        const ComponentRange& c = t->component_range[i];
        const float half_h = 0.5f * (c.max_height - c.min_height);
        dst[i].center = to_world(ctx->space, t->origin, (float(x) + 0.5f) * w, (float(y) + 0.5f) * d,
                                 0.5f * (c.max_height + c.min_height));
        dst[i].radius = dmath::sqrt(0.25f * w * w + 0.25f * d * d + half_h * half_h);
        dst[i].min_height = c.min_height;
        dst[i].max_height = c.max_height;
        dst[i].x = x;
        dst[i].y = y;
    }
    return AGES_OK;
}

Terrain* find_terrain(ages_plugin_ctx* ctx, ages_terrain_inst handle)
{
    return ctx->terrain_ids.valid(handle.id) ? ctx->terrains[HandlePool::index(handle.id)] : nullptr;
}

Asset* find_asset(ages_plugin_ctx* ctx, uint64_t id)
{
    const uint32_t slot = asset_slot(ctx, id);
    return slot < AGES_TERRAIN_MAX_ASSETS ? ctx->core->assets[slot] : nullptr;
}

void update_component_range(Terrain& t, uint32_t component)
{
    const Grid& g = t.grid;
    const uint32_t q = g.quads_per_component;
    const uint32_t x0 = (component % g.layout.components_x) * q, y0 = (component / g.layout.components_x) * q;
    uint32_t lo = 65535u, hi = 0u;
    for (uint32_t y = y0; y <= y0 + q; ++y) {
        const uint16_t* row = g.heights + size_t(y) * g.grid_x;
        for (uint32_t x = x0; x <= x0 + q; ++x) {
            if (row[x] < lo) lo = row[x];
            if (row[x] > hi) hi = row[x];
        }
    }
    const float mid = float(AGES_TERRAIN_HEIGHT_MID), step = g.layout.height_step;
    t.component_range[component] = ComponentRange{(float(lo) - mid) * step, (float(hi) - mid) * step};
}

ages_result create_instance(ages_plugin_ctx* ctx, uint64_t id, const ages_terrain_desc& desc)
{
    if (!finite_v(desc.origin) || !valid_lod(desc.lod)) return AGES_ERR_INVALID_ARG;
    Asset* a = find_asset(ctx, desc.asset_id);
    if (!a) return AGES_ERR_NOT_FOUND;
    Terrain* t = ctx->host.create<Terrain>();
    if (!t) return AGES_ERR_OUT_OF_MEMORY;
    t->id = id;
    t->asset_id = a->id;
    t->origin = desc.origin;
    t->lod = desc.lod;
    t->lod._pad0 = 0;
    t->grid.layout = a->layout;
    t->grid.quads_per_component = quads_per_component(a->layout);
    t->grid.grid_x = a->layout.components_x * t->grid.quads_per_component + 1u;
    t->grid.grid_y = a->layout.components_y * t->grid.quads_per_component + 1u;
    t->grid.layer_count = a->layer_count;
    for (uint32_t v = a->layout.subsection_verts; v > 1u; v >>= 1) ++t->grid.lod_count;
    point_grid_at_asset(*t, *a);
    t->component_range.init(ctx->host);
    t->own_heights.init(ctx->host);
    t->own_weights.init(ctx->host);
    t->own_visibility.init(ctx->host);
    t->dirty_components.init(ctx->host);
    const uint32_t count = component_count(t->grid);
    if (!t->component_range.resize(count) || !t->dirty_components.resize(count)) {
        ctx->host.destroy(t);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memset(t->dirty_components.data(), 0, count);
    for (uint32_t i = 0; i < count; ++i) update_component_range(*t, i);
    ++a->refs;
    ctx->terrains[HandlePool::index(id)] = t;
    return AGES_OK;
}

void destroy_instance(ages_plugin_ctx* ctx, uint32_t index)
{
    Terrain* t = ctx->terrains[index];
    if (!t) return;
    vegetation_on_terrain_destroy(ctx, *t);
    destroy_views(ctx, *t);
    if (Asset* a = find_asset(ctx, t->asset_id)) --a->refs;
    ctx->host.destroy(t);
    ctx->terrains[index] = nullptr;
}

ages_result ensure_editable(ages_plugin_ctx* ctx, Terrain& t)
{
    if (!t.own_heights.empty()) return AGES_OK;
    const Asset* a = find_asset(ctx, t.asset_id);
    if (!a) return AGES_ERR_INTERNAL;
    const uint32_t samples = a->heights.size();
    if (!t.own_heights.resize(samples) || !t.own_weights.resize(a->weights.size()) || !t.own_visibility.resize(samples)) {
        t.own_heights.reset();
        t.own_weights.reset();
        t.own_visibility.reset();
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memcpy(t.own_heights.data(), a->heights.data(), size_t(samples) * sizeof(uint16_t));
    if (a->weights.size()) memcpy(t.own_weights.data(), a->weights.data(), a->weights.size());
    if (a->visibility.empty()) memset(t.own_visibility.data(), 0, samples);
    else memcpy(t.own_visibility.data(), a->visibility.data(), samples);
    t.grid.heights = t.own_heights.data();
    t.grid.weights = t.own_weights.data();
    t.grid.visibility = t.own_visibility.data();
    return AGES_OK;
}

} // namespace ages::terrain
