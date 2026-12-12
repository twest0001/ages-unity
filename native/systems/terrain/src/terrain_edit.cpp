// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runtime brushes and raw region access.
#include "terrain_core.hpp"

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

#include <string.h>

namespace ages::terrain {
namespace {

struct Rect { uint32_t x0, y0, x1, y1; }; // x1, y1 exclusive

// Components that read a sample of [s0, s1) on one axis (borders are shared).
void component_span(uint32_t s0, uint32_t s1, uint32_t q, uint32_t count, uint32_t* c0, uint32_t* c1)
{
    *c0 = s0 == 0 ? 0u : (s0 - 1u) / q;
    const uint32_t hi = (s1 - 1u) / q + 1u;
    *c1 = hi < count ? hi : count;
}

// Update bookkeeping after samples in `r` changed and describe them in `out`.
ages_result finish_edit(ages_plugin_ctx* ctx, Terrain& t, Rect r, uint32_t flags, ages_terrain_dirty* out)
{
    const Grid& g = t.grid;
    const uint32_t q = g.quads_per_component;
    // One sample wider: neighbouring normals change too.
    const uint32_t gx0 = r.x0 ? r.x0 - 1u : 0u, gy0 = r.y0 ? r.y0 - 1u : 0u;
    const uint32_t gx1 = r.x1 < g.grid_x ? r.x1 + 1u : g.grid_x, gy1 = r.y1 < g.grid_y ? r.y1 + 1u : g.grid_y;
    ages_terrain_dirty d{};
    d.x0 = r.x0;
    d.y0 = r.y0;
    d.x1 = r.x1;
    d.y1 = r.y1;
    component_span(gx0, gx1, q, g.layout.components_x, &d.component_x0, &d.component_x1);
    component_span(gy0, gy1, q, g.layout.components_y, &d.component_y0, &d.component_y1);
    d.flags = flags;
    d.content_version = ++t.content_version;
    for (uint32_t cy = d.component_y0; cy < d.component_y1; ++cy) {
        for (uint32_t cx = d.component_x0; cx < d.component_x1; ++cx) {
            const uint32_t c = cy * g.layout.components_x + cx;
            t.dirty_components[c] = 1;
            if (flags & AGES_TERRAIN_DIRTY_HEIGHTS) update_component_range(t, c);
        }
    }
    *out = d;
    return grass_on_edit(ctx, t, d);
}

ages_result no_change(const Terrain& t, ages_terrain_dirty* out)
{
    *out = ages_terrain_dirty{};
    out->content_version = t.content_version;
    return AGES_OK;
}

float noise_lattice(int32_t x, int32_t y, uint32_t seed)
{
    uint32_t h = seed ^ (uint32_t(x) * 0x8DA6B343u) ^ (uint32_t(y) * 0xD8163841u);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return float(h >> 8) * (2.0f / 16777216.0f) - 1.0f; // [-1, 1)
}

float value_noise(float x, float y, uint32_t seed)
{
    if (!(x > -1.0e9f && x < 1.0e9f && y > -1.0e9f && y < 1.0e9f)) return 0.0f;
    int32_t ix = int32_t(x), iy = int32_t(y);
    if (float(ix) > x) --ix;
    if (float(iy) > y) --iy;
    float u = x - float(ix), v = y - float(iy);
    u = u * u * (3.0f - 2.0f * u);
    v = v * v * (3.0f - 2.0f * v);
    const float a = noise_lattice(ix, iy, seed), b = noise_lattice(ix + 1, iy, seed);
    const float c = noise_lattice(ix, iy + 1, seed), d = noise_lattice(ix + 1, iy + 1, seed);
    const float lo = a + (b - a) * u, hi = c + (d - c) * u;
    return lo + (hi - lo) * v;
}

// Set one layer's weight at a sample and rescale the other blended layers so the
// blended weights keep summing to 255.
void set_weight(Terrain& t, size_t sample, uint32_t layer, uint32_t value)
{
    const size_t plane = size_t(t.grid.grid_x) * t.grid.grid_y;
    uint8_t* w = t.own_weights.data();
    if (t.layers[layer].flags & AGES_TERRAIN_LAYER_NO_WEIGHT_BLEND) {
        w[layer * plane + sample] = uint8_t(value);
        return;
    }
    uint32_t others = 0, largest = layer;
    for (uint32_t i = 0; i < t.grid.layer_count; ++i) {
        if (i == layer || (t.layers[i].flags & AGES_TERRAIN_LAYER_NO_WEIGHT_BLEND)) continue;
        const uint32_t v = w[i * plane + sample];
        others += v;
        if (v && (largest == layer || v > w[largest * plane + sample])) largest = i;
    }
    if (others == 0) {
        if (value > w[layer * plane + sample]) w[layer * plane + sample] = uint8_t(value);
        return; // nothing to hand the remainder to
    }
    const uint32_t remaining = 255u - value;
    uint32_t used = 0;
    for (uint32_t i = 0; i < t.grid.layer_count; ++i) {
        if (i == layer || (t.layers[i].flags & AGES_TERRAIN_LAYER_NO_WEIGHT_BLEND)) continue;
        const uint32_t v = w[i * plane + sample] * remaining / others;
        w[i * plane + sample] = uint8_t(v);
        used += v;
    }
    w[largest * plane + sample] = uint8_t(w[largest * plane + sample] + (remaining - used));
    w[layer * plane + sample] = uint8_t(value);
}

bool valid_region(const Grid& g, int32_t kind, uint32_t layer, const ages_terrain_rect* r)
{
    if (!r || kind < AGES_TERRAIN_REGION_HEIGHTS || kind > AGES_TERRAIN_REGION_VISIBILITY) return false;
    if (kind == AGES_TERRAIN_REGION_WEIGHTS && layer >= g.layer_count) return false;
    return r->width && r->height && r->x < g.grid_x && r->y < g.grid_y && r->width <= g.grid_x - r->x
        && r->height <= g.grid_y - r->y;
}

} // namespace

ages_result AGES_CALL a_edit_apply(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_brush* b,
                                   ages_terrain_dirty* out)
{
    if (!ctx || !b || !out || b->size < sizeof(*b)) return AGES_ERR_INVALID_ARG;
    if (b->version != AGES_TERRAIN_BRUSH_VERSION) return AGES_ERR_VERSION;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const int32_t op = b->op;
    if (op < AGES_TERRAIN_BRUSH_RAISE || op > AGES_TERRAIN_BRUSH_FILL) return AGES_ERR_INVALID_ARG;
    if (!finite_v(b->center) || !finite_f(b->radius) || !(b->radius > 0.0f) || !(b->falloff >= 0.0f && b->falloff <= 1.0f)
        || !finite_f(b->strength) || !finite_f(b->target_height))
        return AGES_ERR_INVALID_ARG;
    const bool paint = op == AGES_TERRAIN_BRUSH_PAINT || op == AGES_TERRAIN_BRUSH_ERASE;
    if (paint && b->layer >= t->grid.layer_count) return AGES_ERR_INVALID_ARG;
    if (op == AGES_TERRAIN_BRUSH_NOISE && !(finite_f(b->noise_scale) && b->noise_scale > 0.0f)) return AGES_ERR_INVALID_ARG;

    const Grid& g = t->grid;
    const float sr = g.layout.spacing_right, sf = g.layout.spacing_forward, step = g.layout.height_step;
    const ages_vec3 c = to_local(ctx->space, t->origin, b->center);
    const auto first_at = [](float v, uint32_t n) {
        if (!(v > 0.0f)) return 0u;
        if (v >= float(n)) return n;
        const uint32_t i = uint32_t(v);
        return float(i) < v ? i + 1u : i;
    };
    const auto end_at = [](float v, uint32_t n) {
        if (!(v >= 0.0f)) return 0u;
        return v >= float(n - 1u) ? n : uint32_t(v) + 1u;
    };
    Rect r{first_at((c.x - b->radius) / sr, g.grid_x), first_at((c.y - b->radius) / sf, g.grid_y),
           end_at((c.x + b->radius) / sr, g.grid_x), end_at((c.y + b->radius) / sf, g.grid_y)};
    if (r.x0 >= r.x1 || r.y0 >= r.y1) return no_change(*t, out);

    const ages_result e = ensure_editable(ctx, *t);
    if (e != AGES_OK) return e;

    // Smoothing reads the heights from before this stroke.
    Array<uint16_t> before(ctx->host, AGES_MEM_TEMP);
    const Rect m{r.x0 ? r.x0 - 1u : 0u, r.y0 ? r.y0 - 1u : 0u,
                 r.x1 < g.grid_x ? r.x1 + 1u : g.grid_x, r.y1 < g.grid_y ? r.y1 + 1u : g.grid_y};
    const uint32_t mw = m.x1 - m.x0;
    if (op == AGES_TERRAIN_BRUSH_SMOOTH) {
        if (!before.resize(mw * (m.y1 - m.y0))) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t y = m.y0; y < m.y1; ++y)
            memcpy(before.data() + size_t(y - m.y0) * mw, g.heights + size_t(y) * g.grid_x + m.x0, mw * sizeof(uint16_t));
    }
    const auto old_height = [&](uint32_t x, uint32_t y) {
        return ages_terrain_epic_local_height(before[(y - m.y0) * mw + (x - m.x0)], step);
    };

    for (uint32_t y = r.y0; y < r.y1; ++y) {
        for (uint32_t x = r.x0; x < r.x1; ++x) {
            const float dx = float(x) * sr - c.x, dy = float(y) * sf - c.y;
            const float dist = dmath::sqrt(dx * dx + dy * dy) / b->radius;
            if (dist > 1.0f) continue;
            float w = 1.0f;
            const float inner = 1.0f - b->falloff;
            if (dist > inner && b->falloff > 0.0f) {
                const float k = 1.0f - (dist - inner) / b->falloff;
                w = k * k * (3.0f - 2.0f * k);
            }
            const size_t s = size_t(y) * g.grid_x + x;
            if (op == AGES_TERRAIN_BRUSH_HOLE || op == AGES_TERRAIN_BRUSH_FILL) {
                t->own_visibility[uint32_t(s)] = op == AGES_TERRAIN_BRUSH_HOLE ? 255u : 0u;
                continue;
            }
            if (paint) {
                const size_t at = size_t(b->layer) * g.grid_x * g.grid_y + s;
                const float amount = b->strength * w * 255.0f * (op == AGES_TERRAIN_BRUSH_ERASE ? -1.0f : 1.0f);
                float v = float(g.weights[at]) + amount;
                v = v > 0.0f ? (v < 255.0f ? v : 255.0f) : 0.0f;
                set_weight(*t, s, b->layer, uint32_t(v + 0.5f));
                continue;
            }
            float h = ages_terrain_epic_local_height(g.heights[s], step);
            float k = b->strength * w;
            if (op == AGES_TERRAIN_BRUSH_RAISE) {
                h += k;
            } else if (op == AGES_TERRAIN_BRUSH_NOISE) {
                h += k * value_noise(float(x) * sr / b->noise_scale, float(y) * sf / b->noise_scale, b->seed);
            } else if (op == AGES_TERRAIN_BRUSH_SET) {
                h = b->target_height;
            } else {
                k = k > 0.0f ? (k < 1.0f ? k : 1.0f) : 0.0f;
                float goal = b->target_height;
                if (op == AGES_TERRAIN_BRUSH_SMOOTH) {
                    goal = 0.25f * (old_height(x ? x - 1u : x, y) + old_height(x + 1u < g.grid_x ? x + 1u : x, y)
                                  + old_height(x, y ? y - 1u : y) + old_height(x, y + 1u < g.grid_y ? y + 1u : y));
                }
                h += (goal - h) * k;
            }
            t->own_heights[uint32_t(s)] = ages_terrain_epic_tex_height(h, step);
        }
    }
    const uint32_t flags = paint ? AGES_TERRAIN_DIRTY_WEIGHTS
        : (op >= AGES_TERRAIN_BRUSH_HOLE ? AGES_TERRAIN_DIRTY_VISIBILITY : AGES_TERRAIN_DIRTY_HEIGHTS);
    return finish_edit(ctx, *t, r, flags, out);
}

ages_result AGES_CALL a_region_read(ages_plugin_ctx* ctx, ages_terrain_inst handle, int32_t kind, uint32_t layer,
                                    const ages_terrain_rect* rect, const ages_view* out)
{
    if (!ctx || !out || !out->data) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const Grid& g = t->grid;
    if (!valid_region(g, kind, layer, rect)) return AGES_ERR_INVALID_ARG;
    const size_t elem = kind == AGES_TERRAIN_REGION_HEIGHTS ? 2u : 1u;
    if (out->stride != elem) return AGES_ERR_INVALID_ARG;
    if (out->count < uint64_t(rect->width) * rect->height) return AGES_ERR_BUFFER_TOO_SMALL;
    uint8_t* dst = static_cast<uint8_t*>(out->data);
    for (uint32_t y = 0; y < rect->height; ++y, dst += rect->width * elem) {
        const size_t s = size_t(rect->y + y) * g.grid_x + rect->x;
        if (kind == AGES_TERRAIN_REGION_HEIGHTS) memcpy(dst, g.heights + s, rect->width * elem);
        else if (kind == AGES_TERRAIN_REGION_WEIGHTS) memcpy(dst, g.weights + size_t(layer) * g.grid_x * g.grid_y + s, rect->width);
        else if (g.visibility) memcpy(dst, g.visibility + s, rect->width);
        else memset(dst, 0, rect->width);
    }
    return AGES_OK;
}

ages_result AGES_CALL a_region_write(ages_plugin_ctx* ctx, ages_terrain_inst handle, int32_t kind, uint32_t layer,
                                     const ages_terrain_rect* rect, const ages_cview* data, ages_terrain_dirty* out)
{
    if (!ctx || !data || !data->data || !out) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    if (!valid_region(t->grid, kind, layer, rect)) return AGES_ERR_INVALID_ARG;
    const size_t elem = kind == AGES_TERRAIN_REGION_HEIGHTS ? 2u : 1u;
    if (data->stride != elem || data->count != uint64_t(rect->width) * rect->height) return AGES_ERR_INVALID_ARG;
    const ages_result e = ensure_editable(ctx, *t);
    if (e != AGES_OK) return e;
    const Grid& g = t->grid;
    const uint8_t* src = static_cast<const uint8_t*>(data->data);
    for (uint32_t y = 0; y < rect->height; ++y, src += rect->width * elem) {
        const size_t s = size_t(rect->y + y) * g.grid_x + rect->x;
        if (kind == AGES_TERRAIN_REGION_HEIGHTS) memcpy(t->own_heights.data() + s, src, rect->width * elem);
        else if (kind == AGES_TERRAIN_REGION_WEIGHTS)
            memcpy(t->own_weights.data() + size_t(layer) * g.grid_x * g.grid_y + s, src, rect->width);
        else memcpy(t->own_visibility.data() + s, src, rect->width);
    }
    const uint32_t flags = kind == AGES_TERRAIN_REGION_HEIGHTS ? AGES_TERRAIN_DIRTY_HEIGHTS
        : (kind == AGES_TERRAIN_REGION_WEIGHTS ? AGES_TERRAIN_DIRTY_WEIGHTS : AGES_TERRAIN_DIRTY_VISIBILITY);
    return finish_edit(ctx, *t, Rect{rect->x, rect->y, rect->x + rect->width, rect->y + rect->height}, flags, out);
}

ages_result AGES_CALL a_revert(ages_plugin_ctx* ctx, ages_terrain_inst handle, ages_terrain_dirty* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    if (t->own_heights.empty()) return no_change(*t, out);
    const Asset* a = find_asset(ctx, t->asset_id);
    if (!a) return AGES_ERR_INTERNAL;
    t->grid.heights = a->heights.data();
    t->grid.weights = a->weights.data();
    t->grid.visibility = a->visibility.empty() ? nullptr : a->visibility.data();
    t->own_heights.reset();
    t->own_weights.reset();
    t->own_visibility.reset();
    const ages_result r = finish_edit(ctx, *t, Rect{0, 0, t->grid.grid_x, t->grid.grid_y},
                                      AGES_TERRAIN_DIRTY_HEIGHTS | AGES_TERRAIN_DIRTY_WEIGHTS | AGES_TERRAIN_DIRTY_VISIBILITY,
                                      out);
    memset(t->dirty_components.data(), 0, t->dirty_components.size());
    return r;
}

} // namespace ages::terrain
