// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.h
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_array.h"

namespace ages {
namespace vsm {

namespace {

constexpr uint32_t kTableEntryWidth = AGES_VSM_LEVEL0_DIM_PAGES;                                 // texels
constexpr uint32_t kTableEntryHeight = AGES_VSM_LEVEL0_DIM_PAGES + AGES_VSM_LEVEL0_DIM_PAGES / 2; // with mips
constexpr uint32_t kTableMips = 7;
constexpr uint32_t kReceiverMaskMips = 8;
constexpr uint32_t kHzbMips = 7;  // log2 of the page size
constexpr uint32_t kDirtyFlagSlices = 6;
constexpr uint32_t kMinPoolPages = 256;
constexpr uint32_t kMaxLightsPerPixel = 16;
constexpr float kMinCasterScreenRadius = 0.01f;

uint32_t log2_floor(uint32_t v)
{
    uint32_t n = 0;
    while (v >>= 1) ++n;
    return n;
}

}  // namespace

PoolLayout pool_layout(const ages_vsm_config& config)
{
    PoolLayout l = {};
    l.pages_x = config.max_texture_dim / AGES_VSM_PAGE_SIZE;
    uint32_t pages = config.max_physical_pages;
    if (pages < kMinPoolPages) pages = kMinPoolPages;
    if (pages > l.pages_x * l.pages_x) pages = l.pages_x * l.pages_x;
    l.pages_y = div_up(pages, l.pages_x);
    l.pages = l.pages_x * l.pages_y;
    l.table_entries_per_row = (config.max_texture_dim / 2u) / kTableEntryWidth;
    // One entry is reserved for all the single-page maps.
    l.max_full_maps = l.table_entries_per_row * ((config.max_texture_dim / 2u) / kTableEntryHeight) - 1u;
    return l;
}

int32_t IdAllocator::alloc(bool single_page, uint32_t count, uint32_t max_full)
{
    if (single_page && single + count <= AGES_VSM_MAX_SINGLE_PAGE_MAPS) {
        const uint32_t id = single;
        single += count;
        return static_cast<int32_t>(id);
    }
    if (full + count > max_full) return -1;
    const uint32_t id = AGES_VSM_MAX_SINGLE_PAGE_MAPS + full;
    full += count;
    return static_cast<int32_t>(id);
}

uint32_t page_table_rows(const PoolLayout& layout, uint32_t full_maps)
{
    const uint32_t maps = full_maps < layout.max_full_maps ? full_maps : layout.max_full_maps;
    return div_up(maps + 1u, layout.table_entries_per_row);
}

uint32_t dynamic_word_count(uint32_t caster_slots)
{
    const uint32_t words = div_up(caster_slots, 32u);
    return round_up_pow2(words ? words : 1u);
}

void describe_resources(const ages_vsm_config& config, const ResourceNeeds& needs, ages_vsm_resource_desc* out)
{
    const PoolLayout l = pool_layout(config);
    out->gpu_format = AGES_VSM_GPU_FORMAT;
    out->max_physical_pages = l.pages;
    out->pool_width = l.pages_x * AGES_VSM_PAGE_SIZE;
    out->pool_height = l.pages_y * AGES_VSM_PAGE_SIZE;
    out->pool_width_pages = l.pages_x;
    const bool separate = (config.flags & AGES_VSM_CFG_CACHE) && (config.flags & AGES_VSM_CFG_STATIC_SEPARATE);
    out->pool_slices = separate ? 2u : 1u;
    const bool hzb = (config.flags & AGES_VSM_CFG_HZB_OCCLUSION) != 0;
    out->hzb_width = hzb ? round_up_pow2(out->pool_width) >> 1 : 0u;
    out->hzb_height = hzb ? round_up_pow2(out->pool_height) >> 1 : 0u;
    out->hzb_mips = hzb ? kHzbMips : 0u;
    out->hzb_slices = hzb ? 1u : 0u;

    const uint32_t rows = page_table_rows(l, needs.full_maps);
    out->page_table_width = l.table_entries_per_row * kTableEntryWidth;
    out->page_table_height = rows * kTableEntryHeight;
    out->page_table_mips = kTableMips;

    if (config.flags & AGES_VSM_CFG_RECEIVER_MASK_LOCAL) {
        out->receiver_mask_width = 2u * out->page_table_width;
        out->receiver_mask_height = 2u * out->page_table_height;
        out->receiver_mask_mips = kReceiverMaskMips;
    } else if (config.flags & AGES_VSM_CFG_RECEIVER_MASK_DIRECTIONAL) {
        const uint32_t entries = needs.directional_maps + 1u;
        const uint32_t mask_rows = div_up(entries, l.table_entries_per_row);
        const uint32_t row_entries = mask_rows == 1u ? entries : l.table_entries_per_row;
        out->receiver_mask_width = 2u * row_entries * kTableEntryWidth;
        out->receiver_mask_height = 2u * mask_rows * kTableEntryHeight;
        out->receiver_mask_mips = kReceiverMaskMips;
    } else {
        out->receiver_mask_width = out->receiver_mask_height = out->receiver_mask_mips = 0;
    }

    const uint32_t slots = AGES_VSM_MAX_SINGLE_PAGE_MAPS + rows * l.table_entries_per_row;
    out->projection_buffer_bytes = slots * AGES_VSM_PROJECTION_RECORD_SIZE;
    out->page_list_ints = 4u * (l.pages + 1u);
    out->page_rect_count = round_up_pow2(slots * AGES_VSM_MAX_MIP_LEVELS);
    out->dirty_flag_words = l.pages * kDirtyFlagSlices + 1u;
    out->dynamic_primitive_words = dynamic_word_count(needs.caster_slots);
}

uint32_t entry_mip_count(const CacheEntry& e)
{
    return e.type == AGES_VSM_LIGHT_DIRECTIONAL ? 1u : AGES_VSM_MAX_MIP_LEVELS;
}

uint32_t write_raster_views(const SetupParams& params, const CacheEntry& e, const ages_vsm_light_desc& light,
                            bool prev_data, ages_vsm_raster_view* out)
{
    const bool directional = e.type == AGES_VSM_LIGHT_DIRECTIONAL;
    const uint32_t mips = entry_mip_count(e);
    const bool hzb = (params.config->flags & AGES_VSM_CFG_HZB_OCCLUSION) != 0 && prev_data;

    uint32_t flags = directional ? AGES_VSM_VIEW_FLAG_ORTHO
                                 : AGES_VSM_VIEW_FLAG_DISTANCE_CULL | AGES_VSM_VIEW_FLAG_NEAR_CLIP;
    if (e.uncached) flags |= AGES_VSM_VIEW_FLAG_UNCACHED | AGES_VSM_VIEW_FLAG_MIN_RADIUS_CULL;
    if (e.receiver_mask) flags |= AGES_VSM_VIEW_FLAG_RECEIVER_MASK;

    uint32_t n = 0;
    for (uint32_t map = 0; map < e.map_count; ++map) {
        const CacheMap& m = e.maps()[map];
        ages_vsm_raster_view v;
        memset(&v, 0, sizeof v);
        store_rows(m.tw_to_clip, v.translated_world_to_clip);
        v.flags = flags;
        v.prev_target_id = e.prev_vsm_id >= 0 ? e.prev_vsm_id + static_cast<int32_t>(map) : -1;
        if (hzb && v.prev_target_id >= 0 && m.hzb_prev.valid) {
            // Last frame's matrix, taking this frame's translated world.
            const D3 delta = sub(m.hzb_prev.pre_view_translation, m.pre_view_translation);
            store_rows(mul(translate4(delta), m.hzb_prev.tw_to_clip), v.prev_translated_world_to_clip);
            v.flags |= AGES_VSM_VIEW_FLAG_HZB_TEST;
        }
        split_double(m.pre_view_translation.x, &v.pre_view_translation_high[0], &v.pre_view_translation_low[0]);
        split_double(m.pre_view_translation.y, &v.pre_view_translation_high[1], &v.pre_view_translation_low[1]);
        split_double(m.pre_view_translation.z, &v.pre_view_translation_high[2], &v.pre_view_translation_low[2]);
        v.target_id = e.vsm_id + static_cast<int32_t>(map);
        v.range_cull_distance = static_cast<float>(m.range_cull_distance);
        v.dynamic_depth_cull_min = static_cast<float>(m.depth_cull_min);
        v.dynamic_depth_cull_max = static_cast<float>(m.depth_cull_max);
        v.lighting_channel_mask = light.lighting_channel_mask;
        v.min_screen_radius = e.uncached ? kMinCasterScreenRadius : 0.0f;
        if (directional) {
            v.light_origin_or_dir[0] = -light.direction[0];
            v.light_origin_or_dir[1] = -light.direction[1];
            v.light_origin_or_dir[2] = -light.direction[2];
        } else {
            const D3 origin = add(d3(light.position), m.pre_view_translation);
            v.light_origin_or_dir[0] = static_cast<float>(origin.x);
            v.light_origin_or_dir[1] = static_cast<float>(origin.y);
            v.light_origin_or_dir[2] = static_cast<float>(origin.z);
            v.light_origin_or_dir[3] = 1.0f;
        }
        for (uint32_t mip = 0; mip < mips; ++mip) {
            v.mip_level_and_count = mip | (mips << 8);
            v.lod_scale = static_cast<float>(m.lod_scale / static_cast<double>(1u << mip));
            out[n++] = v;
        }
    }
    return n;
}

void write_frame_constants(const SetupParams& params, const ages_vsm_resource_desc& resources,
                           const ConstantsInput& in, ages_vsm_frame_constants* out)
{
    const ages_vsm_config& c = *params.config;
    const PoolLayout l = pool_layout(c);
    const bool separate =
        params.cache_enabled && (c.flags & AGES_VSM_CFG_CACHE) && (c.flags & AGES_VSM_CFG_STATIC_SEPARATE);

    ConstantsWriter w(out);
    w.u32(in.num_full_maps);
    w.u32(in.num_single_maps);
    w.u32(l.pages);
    w.u32(in.num_slots);
    w.u32(separate ? 1u : 0u);
    w.u32(0u);  // the static HZB slice exists only with a dynamic HZB, which is not built
    w.u32(l.pages_x - 1u);
    w.u32(log2_floor(l.pages_x));
    w.u32(kMaxLightsPerPixel);
    w.float4(1.0f / static_cast<float>(l.pages_x), 1.0f / static_cast<float>(l.pages_y), 1.0f, 1.0f);
    w.int2(static_cast<int32_t>(resources.pool_width), static_cast<int32_t>(resources.pool_height));
    w.int2(static_cast<int32_t>(l.pages_x), static_cast<int32_t>(l.pages_y));
    w.u32(log2_floor(l.table_entries_per_row));
    w.u32(l.table_entries_per_row - 1u);
    const float tw = static_cast<float>(resources.page_table_width);
    const float th = static_cast<float>(resources.page_table_height);
    w.float4(tw, th, 1.0f / tw, 1.0f / th);
    if (resources.receiver_mask_width) {
        const float mw = static_cast<float>(resources.receiver_mask_width);
        const float mh = static_cast<float>(resources.receiver_mask_height);
        w.float4(mw, mh, 1.0f / mw, 1.0f / mh);
    } else {
        w.float4(1.0f, 1.0f, 1.0f, 1.0f);
    }
    w.u32(0u);  // clustered and non-clustered casters both go into coarse pages
    w.f32(c.coarse_page_pixel_threshold_dynamic);
    w.f32(c.coarse_page_pixel_threshold_static);
    w.f32(c.coarse_page_pixel_threshold_dynamic_cluster);
    w.u32(params.frame_number);
    w.f32(params.global_lod_bias);
    w.i32(c.mip_mode_local);
    w.f32(c.screen_ray_length);
    w.f32(c.normal_bias);
    w.u32(c.smrt_adaptive_ray_count);
    w.i32(c.smrt_ray_count_local);
    w.i32(c.smrt_samples_per_ray_local);
    w.f32(c.smrt_extrapolate_max_slope_local);
    w.f32(c.smrt_texel_dither_scale_local);
    w.f32(c.smrt_max_slope_bias_local);
    w.f32(static_cast<float>(1.0 / __builtin_tan(c.smrt_max_ray_angle_from_light)));
    w.i32(c.smrt_ray_count_directional);
    w.i32(c.smrt_samples_per_ray_directional);
    w.f32(c.smrt_extrapolate_max_slope_directional);
    w.f32(c.smrt_texel_dither_scale_directional);
    w.f32(c.smrt_ray_length_scale_directional);
    w.u32(1u);  // SMRTHairRayCount
    w.float4(0.0f, 0.0f, 1.0f, 1.0f);  // RecFilterablePhysicalPoolSize: no filterable pages
    w.u32(0u);  // MaxLightGridEntryIndex
    w.u32(in.directional_light_ids);
}

}  // namespace vsm
}  // namespace ages
