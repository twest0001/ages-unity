// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Views, level of detail, culling, draw lists and GPU texels.
#include "terrain_core.hpp"

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

#include <string.h>

namespace ages::terrain {
namespace {

bool valid_params(const ages_terrain_view_params* p)
{
    if (!p || p->size < sizeof(*p) || p->version != AGES_TERRAIN_VIEW_PARAMS_VERSION) return false;
    return finite_v(p->position) && finite_f(p->screen_multiple) && p->screen_multiple > 0.0f
        && finite_f(p->lod_distance_scale) && p->lod_distance_scale > 0.0f && p->frustum_plane_count <= 6u
        && finite_f(p->max_distance) && p->max_distance >= 0.0f;
}

void component_sphere(const ages_plugin_ctx& ctx, const Terrain& t, uint32_t index, ages_vec3* center, float* radius)
{
    const uint32_t x = index % t.grid.layout.components_x, y = index / t.grid.layout.components_x;
    const float w = float(t.grid.quads_per_component) * t.grid.layout.spacing_right;
    const float d = float(t.grid.quads_per_component) * t.grid.layout.spacing_forward;
    const ComponentRange& c = t.component_range[index];
    const float half_h = 0.5f * (c.max_height - c.min_height);
    *center = to_world(ctx.space, t.origin, (float(x) + 0.5f) * w, (float(y) + 0.5f) * d,
                       0.5f * (c.max_height + c.min_height));
    *radius = dmath::sqrt(0.25f * w * w + 0.25f * d * d + half_h * half_h);
}

// Unit normal (local frame) of a grid sample from the faces around it.
void sample_normal(const Grid& g, uint32_t x, uint32_t y, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    for (int32_t dy = -1; dy <= 0; ++dy) {
        for (int32_t dx = -1; dx <= 0; ++dx) {
            const int64_t qx = int64_t(x) + dx, qy = int64_t(y) + dy;
            if (qx < 0 || qy < 0 || qx >= int64_t(g.grid_x) - 1 || qy >= int64_t(g.grid_y) - 1) continue;
            const uint16_t* row = g.heights + size_t(qy) * g.grid_x + size_t(qx);
            float a[3], b[3];
            ages_terrain_epic_quad_normals(ages_terrain_epic_local_height(row[0], g.layout.height_step),
                                           ages_terrain_epic_local_height(row[1], g.layout.height_step),
                                           ages_terrain_epic_local_height(row[g.grid_x], g.layout.height_step),
                                           ages_terrain_epic_local_height(row[g.grid_x + 1], g.layout.height_step),
                                           g.layout.spacing_right, g.layout.spacing_forward, a, b);
            const bool corner00 = dx == 0 && dy == 0, corner11 = dx == -1 && dy == -1;
            const bool use_a = corner00 || corner11 || (dx == -1 && dy == 0); // (1,0)
            const bool use_b = corner00 || corner11 || (dx == 0 && dy == -1); // (0,1)
            for (int i = 0; i < 3; ++i) {
                if (use_a) out[i] += a[i];
                if (use_b) out[i] += b[i];
            }
        }
    }
    const float len = dmath::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (len > 0.0f) {
        for (int i = 0; i < 3; ++i) out[i] /= len;
    } else {
        out[2] = 1.0f;
    }
}

// Mip a verts x verts plane down `levels` times in place (planes are tight).
template <class T, class F>
void mip_down(T* plane, T* temp, uint32_t verts, uint32_t levels, F mip)
{
    for (uint32_t l = 0; l < levels; ++l, verts >>= 1) {
        mip(plane, verts, verts, temp, verts >> 1);
        memcpy(plane, temp, size_t(verts >> 1) * (verts >> 1) * sizeof(T));
    }
}

} // namespace

void destroy_views(ages_plugin_ctx* ctx, Terrain& t)
{
    for (uint32_t i = 0; i < kMaxViewSlots; ++i) {
        if (ctx->core->views[i].terrain != t.id) continue;
        const uint64_t id = ctx->core->view_ids.id_of_index(i);
        grass_on_view_destroy(ctx, t, id);
        ctx->core->view_ids.free(id);
        ctx->core->views[i].terrain = 0;
    }
}

ages_result AGES_CALL a_view_create(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_view_desc* desc,
                                    ages_terrain_view* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_TERRAIN_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    uint32_t live = 0;
    for (uint32_t i = 0; i < kMaxViewSlots; ++i) live += ctx->core->views[i].terrain == t->id;
    if (live >= AGES_TERRAIN_MAX_VIEWS) return AGES_ERR_STATE;
    const uint64_t id = ctx->core->view_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    ctx->core->views[HandlePool::index(id)].terrain = t->id;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL a_view_destroy(ages_plugin_ctx* ctx, ages_terrain_inst handle, ages_terrain_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Terrain* t = find_terrain(ctx, handle);
    if (!t || !ctx->core->view_ids.valid(view.id) || ctx->core->views[HandlePool::index(view.id)].terrain != t->id)
        return AGES_ERR_INVALID_HANDLE;
    grass_on_view_destroy(ctx, *t, view.id);
    ctx->core->views[HandlePool::index(view.id)].terrain = 0;
    ctx->core->view_ids.free(view.id);
    return AGES_OK;
}

bool view_belongs(ages_plugin_ctx* ctx, const Terrain& t, uint64_t view_id)
{
    return ctx->core->view_ids.valid(view_id) && ctx->core->views[HandlePool::index(view_id)].terrain == t.id;
}

bool sphere_visible(const ages_terrain_view_params& p, ages_vec3 c, float radius)
{
    for (uint32_t i = 0; i < p.frustum_plane_count; ++i) {
        const float* n = p.frustum_planes + 4u * i;
        if (n[0] * c.x + n[1] * c.y + n[2] * c.z + n[3] < -radius) return false;
    }
    if (p.max_distance > 0.0f) {
        const float x = c.x - p.position.x, y = c.y - p.position.y, z = c.z - p.position.z;
        const float reach = p.max_distance + radius;
        if (x * x + y * y + z * z > reach * reach) return false;
    }
    return true;
}

ages_result AGES_CALL a_lod_range(ages_plugin_ctx* ctx, ages_terrain_inst handle, const ages_terrain_view_params* params,
                                  uint32_t begin, uint32_t end, float* out)
{
    if (!ctx || !out || !valid_params(params)) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    if (begin > end || end > component_count(t->grid)) return AGES_ERR_INVALID_ARG;
    ages_terrain_epic_lod lod;
    ages_terrain_epic_lod_init(&t->lod, t->grid.lod_count, &lod);
    const float centimetre = 0.01f / ctx->space.meters_per_unit;
    float scale_sq = params->lod_distance_scale * params->lod_distance_scale;
    if (scale_sq < 1.0e-8f) scale_sq = 1.0e-8f;
    for (uint32_t i = begin; i < end; ++i) {
        float value = float(lod.forced_lod);
        if (lod.forced_lod < 0) {
            ages_vec3 c;
            float radius;
            component_sphere(*ctx, *t, i, &c, &radius);
            const float x = c.x - params->position.x, y = c.y - params->position.y, z = c.z - params->position.z;
            const float size_sq = ages_terrain_epic_screen_radius_sq(radius, x * x + y * y + z * z,
                                                                     params->screen_multiple, centimetre * centimetre);
            value = ages_terrain_epic_lod_from_screen_size(&lod, size_sq / scale_sq);
        }
        const float last = float(lod.last_lod);
        out[i] = value > 0.0f ? (value < last ? value : last) : 0.0f;
    }
    return AGES_OK;
}

ages_result AGES_CALL a_build_draw_list(ages_plugin_ctx* ctx, ages_terrain_inst handle,
                                        const ages_terrain_view_params* params, const float* section_lod,
                                        const ages_view* out_instances, ages_terrain_draw_list* out)
{
    if (!ctx || !section_lod || !out_instances || !out || !valid_params(params)) return AGES_ERR_INVALID_ARG;
    if (out->size < sizeof(*out) || out->version != AGES_TERRAIN_DRAW_LIST_VERSION) return AGES_ERR_INVALID_ARG;
    if (!out_instances->data || out_instances->stride != sizeof(ages_terrain_draw_instance)) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const uint32_t components = component_count(t->grid), subs = t->grid.layout.subsections;
    const uint32_t last = t->grid.lod_count - 1u;
    const auto mesh_lod = [&](uint32_t i) {
        const float v = section_lod[i];
        const uint32_t l = v > 0.0f ? uint32_t(v) : 0u;
        return l < last ? l : last;
    };
    const auto visible = [&](uint32_t i) {
        ages_vec3 c;
        float radius;
        component_sphere(*ctx, *t, i, &c, &radius);
        return sphere_visible(*params, c, radius);
    };
    uint32_t count[AGES_TERRAIN_MAX_LODS] = {}, total = 0, shown = 0;
    for (uint32_t i = 0; i < components; ++i) {
        if (!visible(i)) continue;
        count[mesh_lod(i)] += subs * subs;
        total += subs * subs;
        ++shown;
    }
    out->total = total;
    out->visible_components = shown;
    uint32_t first = 0, next[AGES_TERRAIN_MAX_LODS];
    for (uint32_t l = 0; l < AGES_TERRAIN_MAX_LODS; ++l) {
        out->first[l] = next[l] = first;
        out->count[l] = count[l];
        first += count[l];
    }
    if (out_instances->count < total) return AGES_ERR_BUFFER_TOO_SMALL;
    ages_terrain_draw_instance* dst = static_cast<ages_terrain_draw_instance*>(out_instances->data);
    for (uint32_t i = 0; i < components; ++i) {
        if (!visible(i)) continue;
        const uint32_t l = mesh_lod(i);
        for (uint32_t sy = 0; sy < subs; ++sy)
            for (uint32_t sx = 0; sx < subs; ++sx) dst[next[l]++] = ages_terrain_draw_instance{i, sx, sy, l};
    }
    return AGES_OK;
}

ages_result AGES_CALL a_texels_range(ages_plugin_ctx* ctx, ages_terrain_inst handle, int32_t kind, uint32_t mip,
                                     uint32_t group, uint32_t begin, uint32_t end, const ages_view* out)
{
    if (!ctx || !out || !out->data) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const Grid& g = t->grid;
    if (kind < AGES_TERRAIN_TEXELS_HEIGHT_NORMAL || kind > AGES_TERRAIN_TEXELS_VISIBILITY) return AGES_ERR_INVALID_ARG;
    if (mip >= g.lod_count || begin > end || end > component_count(g)) return AGES_ERR_INVALID_ARG;
    if (kind == AGES_TERRAIN_TEXELS_WEIGHTS && uint64_t(group) * 4u >= g.layer_count) return AGES_ERR_INVALID_ARG;
    const uint32_t v = g.layout.subsection_verts, vm = v >> mip, subs = g.layout.subsections;
    const uint32_t width = g.layout.components_x * subs * vm, height = g.layout.components_y * subs * vm;
    const uint32_t stride = kind == AGES_TERRAIN_TEXELS_VISIBILITY ? 1u : 4u;
    if (out->stride != stride) return AGES_ERR_INVALID_ARG;
    if (out->count < uint64_t(width) * height) return AGES_ERR_BUFFER_TOO_SMALL;

    // Scratch: a height plane, four byte planes and a mip temporary.
    const size_t n = size_t(v) * v;
    uint16_t* heights = ctx->host.alloc<uint16_t>(n * 2u, AGES_MEM_TEMP);
    uint8_t* bytes = ctx->host.alloc<uint8_t>(n * 5u, AGES_MEM_TEMP);
    if (!heights || !bytes) {
        ctx->host.free(heights);
        ctx->host.free(bytes);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    uint8_t* plane[4] = {bytes, bytes + n, bytes + 2u * n, bytes + 3u * n};
    uint8_t* temp = bytes + 4u * n;
    uint8_t* texels = static_cast<uint8_t*>(out->data);

    for (uint32_t c = begin; c < end; ++c) {
        const uint32_t cx = c % g.layout.components_x, cy = c / g.layout.components_x;
        for (uint32_t sy = 0; sy < subs; ++sy) {
            for (uint32_t sx = 0; sx < subs; ++sx) {
                const uint32_t x0 = cx * g.quads_per_component + sx * (v - 1u);
                const uint32_t y0 = cy * g.quads_per_component + sy * (v - 1u);
                for (uint32_t y = 0; y < v; ++y) {
                    for (uint32_t x = 0; x < v; ++x) {
                        const size_t s = size_t(y0 + y) * g.grid_x + x0 + x, d = size_t(y) * v + x;
                        if (kind == AGES_TERRAIN_TEXELS_HEIGHT_NORMAL) {
                            float nrm[3];
                            sample_normal(g, x0 + x, y0 + y, nrm);
                            uint8_t rgba[4];
                            ages_terrain_epic_pack_texel(g.heights[s], nrm[0], nrm[1], rgba);
                            heights[d] = g.heights[s];
                            plane[2][d] = rgba[2];
                            plane[3][d] = rgba[3];
                        } else if (kind == AGES_TERRAIN_TEXELS_WEIGHTS) {
                            for (uint32_t k = 0; k < 4u; ++k) {
                                const uint32_t layer = group * 4u + k;
                                plane[k][d] = layer < g.layer_count
                                    ? g.weights[size_t(layer) * g.grid_x * g.grid_y + s] : 0u;
                            }
                        } else {
                            plane[0][d] = g.visibility ? g.visibility[s] : 0u;
                        }
                    }
                }
                if (kind == AGES_TERRAIN_TEXELS_HEIGHT_NORMAL) {
                    mip_down(heights, heights + n, v, mip, ages_terrain_epic_mip_u16);
                    mip_down(plane[2], temp, v, mip, ages_terrain_epic_mip_u8);
                    mip_down(plane[3], temp, v, mip, ages_terrain_epic_mip_u8);
                } else {
                    const uint32_t planes = kind == AGES_TERRAIN_TEXELS_WEIGHTS ? 4u : 1u;
                    for (uint32_t k = 0; k < planes; ++k) mip_down(plane[k], temp, v, mip, ages_terrain_epic_mip_u8);
                }
                for (uint32_t y = 0; y < vm; ++y) {
                    const size_t row = size_t((cy * subs + sy) * vm + y) * width + (cx * subs + sx) * vm;
                    for (uint32_t x = 0; x < vm; ++x) {
                        const size_t d = size_t(y) * vm + x;
                        uint8_t* px = texels + (row + x) * stride;
                        if (kind == AGES_TERRAIN_TEXELS_HEIGHT_NORMAL) {
                            px[0] = uint8_t(heights[d] >> 8);
                            px[1] = uint8_t(heights[d] & 255u);
                            px[2] = plane[2][d];
                            px[3] = plane[3][d];
                        } else if (kind == AGES_TERRAIN_TEXELS_WEIGHTS) {
                            for (uint32_t k = 0; k < 4u; ++k) px[k] = plane[k][d];
                        } else {
                            px[0] = plane[0][d];
                        }
                    }
                }
            }
        }
    }
    ctx->host.free(heights);
    ctx->host.free(bytes);
    return AGES_OK;
}

} // namespace ages::terrain
