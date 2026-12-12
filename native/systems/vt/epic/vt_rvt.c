// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/VT/RuntimeVirtualTexture.cpp (GetProducerDescription, layer
//             formats, sRGB flags, default priorities) and Engine/Classes/VT/RuntimeVirtualTexture.h (clamps);
//           Engine/Source/Runtime/Renderer/Private/VT/RuntimeVirtualTextureProducer.cpp (page UV range);
//           Engine/Source/Runtime/Renderer/Private/VT/RuntimeVirtualTextureRender.cpp (page view);
//           Engine/Source/Runtime/Renderer/Private/VT/RuntimeVirtualTextureSceneProxy.cpp (dirty bounds);
//           Engine/Source/Runtime/Renderer/Private/VT/AllocatedVirtualTexture.cpp (maximum level, sampling constants)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* A runtime virtual texture is a box: u and v run along two of its axes and the
 * third is height. Changed from UE: the box is three axes and three sizes in
 * host units, not a transform. */

#include <math.h>
#include <string.h>

#include "ages/epic/ages_vt_epic.h"

static uint32_t vt_pow2_clamped(uint32_t v, uint32_t lo, uint32_t hi)
{
    uint32_t p = lo;
    while (p < hi && p < v)
        p *= 2u;
    return p;
}

static uint32_t vt_clamp(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static uint32_t vt_ceil_log2(uint32_t v)
{
    uint32_t l = 0;
    while ((1u << l) < v)
        ++l;
    return l;
}

ages_result ages_vt_epic_layers(uint32_t material_type, uint32_t compress, ages_vt_pool_desc* d)
{
    uint32_t count = 1, f0, f1 = AGES_VT_FORMAT_NONE, srgb0 = 0;
    switch (material_type) {
    case AGES_VT_MATERIAL_BASE_COLOR:
        f0 = compress ? AGES_VT_FORMAT_BC1 : AGES_VT_FORMAT_BGRA8;
        srgb0 = AGES_VT_LAYER_SRGB;
        break;
    case AGES_VT_MATERIAL_MASK4:
        f0 = compress ? AGES_VT_FORMAT_BC3 : AGES_VT_FORMAT_BGRA8;
        break;
    case AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS:
        /* sRGB is encoded and decoded by the shaders, the texture is linear */
        count = 2;
        f0 = compress ? AGES_VT_FORMAT_BC1 : AGES_VT_FORMAT_BGRA8;
        f1 = compress ? AGES_VT_FORMAT_BC3 : AGES_VT_FORMAT_BGRA8;
        break;
    case AGES_VT_MATERIAL_BASE_COLOR_NORMAL_SPECULAR:
        count = 2;
        f0 = compress ? AGES_VT_FORMAT_BC3 : AGES_VT_FORMAT_BGRA8;
        f1 = f0;
        srgb0 = AGES_VT_LAYER_SRGB;
        break;
    case AGES_VT_MATERIAL_WORLD_HEIGHT:
        f0 = AGES_VT_FORMAT_R16;
        break;
    case AGES_VT_MATERIAL_DISPLACEMENT:
        f0 = compress ? AGES_VT_FORMAT_BC4 : AGES_VT_FORMAT_R16;
        break;
    case 4u: /* the two YCoCg layouts */
    case 5u:
        return AGES_ERR_UNSUPPORTED;
    default:
        return AGES_ERR_INVALID_ARG;
    }
    d->layer_count = count;
    d->layer_format[0] = f0;
    d->layer_format[1] = f1;
    d->layer_format[2] = AGES_VT_FORMAT_NONE;
    d->layer_flags[0] = srgb0;
    d->layer_flags[1] = 0;
    d->layer_flags[2] = 0;
    return AGES_OK;
}

static uint32_t vt_default_priority(uint32_t material_type)
{
    switch (material_type) {
    case AGES_VT_MATERIAL_MASK4:        return AGES_VT_PRIORITY_BELOW_NORMAL;
    case AGES_VT_MATERIAL_WORLD_HEIGHT: return AGES_VT_PRIORITY_LOW;
    case AGES_VT_MATERIAL_DISPLACEMENT: return AGES_VT_PRIORITY_LOWER;
    default:                            return AGES_VT_PRIORITY_HIGH;
    }
}

uint32_t ages_vt_epic_max_level(uint32_t width_in_pages, uint32_t height_in_pages, uint32_t remove_low_mips)
{
    uint32_t longer = width_in_pages > height_in_pages ? width_in_pages : height_in_pages;
    uint32_t shorter = width_in_pages > height_in_pages ? height_in_pages : width_in_pages;
    uint32_t levels = vt_ceil_log2(longer), limit = vt_ceil_log2(shorter);
    levels = levels > remove_low_mips ? levels - remove_low_mips : 0u;
    /* An allocated texture stops where its short side is one page. */
    if (levels > limit)
        levels = limit;
    return levels < AGES_VT_MAX_LEVELS - 1u ? levels : AGES_VT_MAX_LEVELS - 1u;
}

ages_result ages_vt_epic_describe_rvt(const ages_vt_rvt_settings* s, const ages_vt_volume* volume,
                                      ages_vt_pool_desc* pool, ages_vt_texture_desc* tex)
{
    uint32_t size, width, height, shift;
    float aspect;
    ages_result r;

    memset(pool, 0, sizeof(*pool));
    memset(tex, 0, sizeof(*tex));
    pool->size = sizeof(*pool);
    pool->version = AGES_VT_POOL_DESC_VERSION;
    r = ages_vt_epic_layers(s->material_type, s->compress, pool);
    if (r != AGES_OK)
        return r;
    pool->tile_size = vt_pow2_clamped(s->tile_size, AGES_VT_MIN_TILE_SIZE, AGES_VT_MAX_TILE_SIZE);
    pool->tile_border = vt_clamp(s->tile_border + (s->tile_border & 1u), 0u, AGES_VT_MAX_TILE_BORDER);
    pool->width_in_pages = vt_clamp(s->pool_width_in_pages, 2u, AGES_VT_MAX_POOL_WIDTH);

    /* Width and height best matching the aspect ratio of the box. */
    size = vt_pow2_clamped(s->size_in_pages, 1u, AGES_VT_MAX_SIZE_IN_PAGES);
    aspect = log2f(volume->size_u / volume->size_v);
    shift = (uint32_t)vt_clamp((uint32_t)floorf(fabsf(aspect) + 0.5f), 0u, 31u);
    width = height = size;
    if (aspect >= 0.0f)
        height = size >> shift ? size >> shift : 1u;
    else
        width = size >> shift ? size >> shift : 1u;

    tex->size = sizeof(*tex);
    tex->version = AGES_VT_TEXTURE_DESC_VERSION;
    tex->material_type = s->material_type;
    tex->width_in_pages = width;
    tex->height_in_pages = height;
    tex->remove_low_mips = vt_clamp(s->remove_low_mips, 0u, 5u);
    tex->priority = vt_default_priority(s->material_type);
    tex->flags = AGES_VT_TEXTURE_CLEAR;
    tex->volume = *volume;
    return AGES_OK;
}

void ages_vt_epic_page_view(const ages_vt_texture_desc* t, const ages_vt_pool_desc* pool,
                            uint32_t vaddress, uint32_t level, ages_vt_page* page)
{
    const ages_vt_volume* v = &t->volume;
    /* the address is in level-0 units; x, y count pages of this level */
    float x = (float)(ages_vt_epic_compact_bits(vaddress) >> level);
    float y = (float)(ages_vt_epic_compact_bits(vaddress >> 1) >> level);
    float divisor_x = (float)t->width_in_pages / (float)(1u << level);
    float divisor_y = (float)t->height_in_pages / (float)(1u << level);
    float size_x = 1.0f / divisor_x, size_y = 1.0f / divisor_y;
    float border = (float)pool->tile_border / (float)pool->tile_size;
    float ext_x = size_x * (1.0f + 2.0f * border), ext_y = size_y * (1.0f + 2.0f * border);
    float min_x = x / divisor_x - size_x * border, min_y = y / divisor_y - size_y * border;
    double cu = (double)(min_x + 0.5f * ext_x) * v->size_u;
    double cv = (double)(min_y + 0.5f * ext_y) * v->size_v;

    page->center[0] = v->origin[0] + cu * v->axis_u.x + cv * v->axis_v.x + (double)v->size_up * v->axis_up.x;
    page->center[1] = v->origin[1] + cu * v->axis_u.y + cv * v->axis_v.y + (double)v->size_up * v->axis_up.y;
    page->center[2] = v->origin[2] + cu * v->axis_u.z + cv * v->axis_v.z + (double)v->size_up * v->axis_up.z;
    page->axis_u = v->axis_u;
    page->axis_v = v->axis_v;
    page->axis_up = v->axis_up;
    page->half_u = 0.5f * ext_x * v->size_u;
    page->half_v = 0.5f * ext_y * v->size_v;
    page->depth = v->size_up;
    page->uv_min[0] = min_x;
    page->uv_min[1] = min_y;
    page->uv_size[0] = ext_x;
    page->uv_size[1] = ext_y;
    page->level = level;
}

int ages_vt_epic_box_to_texels(const ages_vt_texture_desc* t, uint32_t tile_size, const double aabb_min[3],
                               const double aabb_max[3], uint32_t out[4])
{
    const ages_vt_volume* v = &t->volume;
    double lo[2] = { 0.0, 0.0 }, hi[2] = { 0.0, 0.0 };
    double texels[2];
    uint32_t corner, axis;
    texels[0] = (double)t->width_in_pages * tile_size;
    texels[1] = (double)t->height_in_pages * tile_size;
    for (corner = 0; corner < 8; ++corner) {
        double d[3], uv[2];
        for (axis = 0; axis < 3; ++axis)
            d[axis] = ((corner >> axis) & 1u ? aabb_max[axis] : aabb_min[axis]) - v->origin[axis];
        uv[0] = (d[0] * v->axis_u.x + d[1] * v->axis_u.y + d[2] * v->axis_u.z) / v->size_u;
        uv[1] = (d[0] * v->axis_v.x + d[1] * v->axis_v.y + d[2] * v->axis_v.z) / v->size_v;
        for (axis = 0; axis < 2; ++axis) {
            if (corner == 0 || uv[axis] < lo[axis])
                lo[axis] = uv[axis];
            if (corner == 0 || uv[axis] > hi[axis])
                hi[axis] = uv[axis];
        }
    }
    for (axis = 0; axis < 2; ++axis) {
        double a = floor(lo[axis] * texels[axis]), b = ceil(hi[axis] * texels[axis]);
        if (!(a > 0.0))
            a = 0.0;
        if (b > texels[axis])
            b = texels[axis];
        if (!(a < b))
            return 0;
        out[axis] = (uint32_t)a;
        out[axis + 2] = (uint32_t)b;
    }
    return 1;
}

void ages_vt_epic_constants(const ages_vt_texture_desc* t, const ages_vt_pool_desc* pool, uint32_t table_id,
                            uint32_t max_level, float mip_bias, uint32_t max_anisotropy, int root_mapped,
                            const double render_origin[3], ages_vt_gpu_texture* out)
{
    const ages_vt_volume* v = &t->volume;
    float atlas = (float)(pool->width_in_pages * (pool->tile_size + 2u * pool->tile_border));
    uint32_t aniso_log2 = 0;
    memset(out, 0, sizeof(*out));
    while ((2u << aniso_log2) <= max_anisotropy)
        ++aniso_log2;
    out->origin_cr[0] = (float)(v->origin[0] - render_origin[0]);
    out->origin_cr[1] = (float)(v->origin[1] - render_origin[1]);
    out->origin_cr[2] = (float)(v->origin[2] - render_origin[2]);
    out->axis_u_over_size[0] = v->axis_u.x / v->size_u;
    out->axis_u_over_size[1] = v->axis_u.y / v->size_u;
    out->axis_u_over_size[2] = v->axis_u.z / v->size_u;
    out->axis_v_over_size[0] = v->axis_v.x / v->size_v;
    out->axis_v_over_size[1] = v->axis_v.y / v->size_v;
    out->axis_v_over_size[2] = v->axis_v.z / v->size_v;
    out->axis_up_over_size[0] = v->axis_up.x / v->size_up;
    out->axis_up_over_size[1] = v->axis_up.y / v->size_up;
    out->axis_up_over_size[2] = v->axis_up.z / v->size_up;
    out->height_unpack[0] = v->size_up;
    out->height_unpack[1] = (float)(v->origin[0] * v->axis_up.x + v->origin[1] * v->axis_up.y +
                                    v->origin[2] * v->axis_up.z);
    out->table[0] = t->width_in_pages;
    out->table[1] = t->height_in_pages;
    out->table[2] = max_level;
    out->table[3] = table_id << 28;
    out->atlas[0] = (float)(pool->tile_size + 2u * pool->tile_border) / atlas;
    out->atlas[1] = (float)pool->tile_size / atlas;
    out->atlas[2] = (float)pool->tile_border / atlas;
    out->atlas[3] = (float)aniso_log2;
    out->bias[0] = mip_bias;
    {
        uint32_t log2_tile = 0;
        while ((2u << log2_tile) <= pool->tile_size)
            ++log2_tile;
        out->bias[1] = (float)log2_tile;
    }
    out->bias[3] = root_mapped ? 1.0f : 0.0f;
}
