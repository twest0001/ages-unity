// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Collision export, in the ages_phys heightfield layout.
#include "terrain_core.hpp"

#include "ages/epic/ages_terrain_epic.h"

#include <string.h>

namespace ages::terrain {
namespace {

uint32_t cells_per_component(const Grid& g, uint32_t lod)
{
    return g.layout.subsections * ((g.layout.subsection_verts >> lod) - 1u);
}

} // namespace

ages_result AGES_CALL a_collision_info(ages_plugin_ctx* ctx, ages_terrain_inst handle, uint32_t lod,
                                       ages_terrain_collision_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_TERRAIN_COLLISION_INFO_VERSION) return AGES_ERR_VERSION;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const Grid& g = t->grid;
    if (lod >= g.lod_count) return AGES_ERR_INVALID_ARG;
    out->cells_per_side = cells_per_component(g, lod);
    out->samples_per_side = out->cells_per_side + 1u;
    out->spacing_right = float(g.quads_per_component) * g.layout.spacing_right / float(out->cells_per_side);
    out->spacing_forward = float(g.quads_per_component) * g.layout.spacing_forward / float(out->cells_per_side);
    out->component_count = component_count(g);
    out->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL a_collision_range(ages_plugin_ctx* ctx, ages_terrain_inst handle, uint32_t lod, uint32_t begin,
                                        uint32_t end, const ages_view* out_heights, const ages_view* out_materials)
{
    if (!ctx || !out_heights || !out_heights->data || out_heights->stride != sizeof(float)) return AGES_ERR_INVALID_ARG;
    const Terrain* t = find_terrain(ctx, handle);
    if (!t) return AGES_ERR_INVALID_HANDLE;
    const Grid& g = t->grid;
    if (lod >= g.lod_count || begin > end || end > component_count(g)) return AGES_ERR_INVALID_ARG;
    const uint32_t cells = cells_per_component(g, lod), side = cells + 1u;
    const uint32_t v = g.layout.subsection_verts, vm = v >> lod, subs = g.layout.subsections;
    if (out_heights->count < uint64_t(end) * side * side) return AGES_ERR_BUFFER_TOO_SMALL;
    const bool materials = out_materials && out_materials->data;
    if (materials && out_materials->stride != 1u) return AGES_ERR_INVALID_ARG;
    if (materials && out_materials->count < uint64_t(end) * cells * cells) return AGES_ERR_BUFFER_TOO_SMALL;

    const size_t n = size_t(v) * v;
    uint16_t* plane = ctx->host.alloc<uint16_t>(n * 2u, AGES_MEM_TEMP);
    if (!plane) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t c = begin; c < end; ++c) {
        const uint32_t x0 = (c % g.layout.components_x) * g.quads_per_component;
        const uint32_t y0 = (c / g.layout.components_x) * g.quads_per_component;
        float* heights = static_cast<float*>(out_heights->data) + size_t(c) * side * side;
        for (uint32_t sy = 0; sy < subs; ++sy) {
            for (uint32_t sx = 0; sx < subs; ++sx) {
                for (uint32_t y = 0; y < v; ++y)
                    memcpy(plane + size_t(y) * v,
                           g.heights + size_t(y0 + sy * (v - 1u) + y) * g.grid_x + x0 + sx * (v - 1u),
                           v * sizeof(uint16_t));
                for (uint32_t l = 0, verts = v; l < lod; ++l, verts >>= 1) {
                    ages_terrain_epic_mip_u16(plane, verts, verts, plane + n, verts >> 1);
                    memcpy(plane, plane + n, size_t(verts >> 1) * (verts >> 1) * sizeof(uint16_t));
                }
                for (uint32_t y = 0; y < vm; ++y)
                    for (uint32_t x = 0; x < vm; ++x)
                        heights[size_t(sy * (vm - 1u) + y) * side + sx * (vm - 1u) + x] =
                            ages_terrain_epic_local_height(plane[size_t(y) * vm + x], g.layout.height_step);
            }
        }
        if (!materials) continue;
        uint8_t* mat = static_cast<uint8_t*>(out_materials->data) + size_t(c) * cells * cells;
        const size_t area = size_t(g.grid_x) * g.grid_y;
        for (uint32_t y = 0; y < cells; ++y) {
            for (uint32_t x = 0; x < cells; ++x) {
                // The LOD 0 sample nearest the cell's (0,0) corner.
                const uint32_t gx = x0 + (x * g.quads_per_component + cells / 2u) / cells;
                const uint32_t gy = y0 + (y * g.quads_per_component + cells / 2u) / cells;
                const size_t s = size_t(gy) * g.grid_x + gx;
                uint8_t w[AGES_TERRAIN_MAX_LAYERS] = {};
                for (uint32_t i = 0; i < g.layer_count; ++i) w[i] = g.weights[i * area + s];
                mat[size_t(y) * cells + x] =
                    ages_terrain_epic_dominant_layer(w, g.layer_count, g.visibility ? g.visibility[s] : 0u);
            }
        }
    }
    ctx->host.free(plane);
    return AGES_OK;
}

} // namespace ages::terrain
