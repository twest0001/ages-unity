// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_clipmap.h"

namespace ages {
namespace vsm {

namespace {

constexpr int32_t kPagesPerRadius = AGES_VSM_LEVEL0_DIM_PAGES / 4;

// Radius of a clipmap level, host units (fractional levels allowed).
double level_radius(double level) { return __builtin_pow(2.0, level + 1.0); }

// Host level of the reference's level 0 (radius 2 cm).
int32_t smallest_level(const ages_space& space)
{
    return static_cast<int32_t>(round_half_up(1.0 + __builtin_log2(0.01 / space.meters_per_unit))) - 1;
}

M4 reversed_z_ortho(double width, double height, double z_scale, double z_offset)
{
    M4 m = zero4();
    m.m[0][0] = 1.0 / width;
    m.m[1][1] = 1.0 / height;
    m.m[2][2] = -z_scale;
    m.m[3][2] = 1.0 - z_offset * z_scale;
    m.m[3][3] = 1.0;
    return m;
}

}  // namespace

ClipmapLevels clipmap_level_range(const ages_vsm_config& config, const ages_space& space,
                                  const ages_vsm_view_desc& view)
{
    int32_t first = config.clipmap_first_level;
    int32_t last = config.clipmap_last_level;
    if (view_is_ortho(view)) {
        const double p00 = __builtin_fabs(view.view_to_clip[0]);
        if (p00 > 0.0) {
            const double estimate = __builtin_floor(__builtin_log2(1.0 / p00));
            if (estimate > first) first = static_cast<int32_t>(min_d(estimate, 62.0));
        }
    }
    const int32_t lowest = smallest_level(space);
    if (first < lowest) first = lowest;
    if (last < first) last = first;
    uint32_t count = static_cast<uint32_t>(last - first) + 1u;
    if (count > kMaxMapsPerEntry) count = kMaxMapsPerEntry;
    return ClipmapLevels{first, count};
}

void clipmap_setup(const SetupParams& params, CacheEntry* entry, const ages_vsm_light_desc& light, double mobility,
                   const ages_vsm_view_desc& view, uint32_t light_slot, uint32_t view_slot)
{
    const ages_vsm_config& config = *params.config;
    const ClipmapLevels levels = clipmap_level_range(config, *params.space, view);
    const uint32_t count = levels.count < entry->map_count ? levels.count : entry->map_count;
    const int32_t first = levels.first;
    const int32_t last = first + static_cast<int32_t>(count) - 1;

    const D3 direction = d3(light.direction);
    D3 right, up;
    light_basis(*params.space, direction, &right, &up);
    // Light view space: x = -up, y = right, z = the way light travels.
    M4 world_to_light = identity4();
    const D3 col_x = neg(up);
    world_to_light.m[0][0] = col_x.x, world_to_light.m[1][0] = col_x.y, world_to_light.m[2][0] = col_x.z;
    world_to_light.m[0][1] = right.x, world_to_light.m[1][1] = right.y, world_to_light.m[2][1] = right.z;
    world_to_light.m[0][2] = direction.x, world_to_light.m[1][2] = direction.y, world_to_light.m[2][2] = direction.z;
    const M4 light_to_world = transpose(world_to_light);

    const bool ortho = view_is_ortho(view);
    D3 world_origin = d3(view.origin);
    if (ortho && view.ortho_focus_distance > 0.0f)
        world_origin = add(world_origin, mul(view_forward(view), view.ortho_focus_distance));

    const double p00 = max_d(__builtin_fabs(view.view_to_clip[0]), 1e-12);
    double viewport_width = view.viewport_width;
    if (ortho) {
        // The reference clamps to one pixel per centimetre.
        const double width_cm = __builtin_ceil(2.0 / p00 * (params.space->meters_per_unit / 0.01));
        viewport_width = max_d(width_cm, viewport_width);
    }
    viewport_width = max_d(viewport_width, config.min_camera_viewport_width);
    viewport_width = max_d(viewport_width, 1.0);
    const double camera_lod_scale = 0.5 / p00 * (AGES_VSM_VIRTUAL_RESOLUTION / viewport_width);

    double bias = interpolate_resolution_bias(config.resolution_lod_bias_directional,
                                              config.resolution_lod_bias_directional_moving, mobility);
    bias += __builtin_log2(camera_lod_scale) + light.resolution_lod_bias;
    // Perspective biases are unitless; an orthographic one is a level, so its floor moves with the units.
    bias = max_d(ortho ? __builtin_log2(0.01 / params.space->meters_per_unit) : 0.0, bias);
    if (!is_finite(bias)) bias = 0.0;

    const bool force = !params.cache_enabled || (config.flags & AGES_VSM_CFG_FORCE_INVALIDATE_DIRECTIONAL) != 0 ||
                       (light.flags & AGES_VSM_LIGHT_FORCE_INVALIDATE) != 0 || entry->transient;
    const bool receiver_mask = (config.flags & AGES_VSM_CFG_RECEIVER_MASK_DIRECTIONAL) != 0;
    const bool cull_tightly = (config.flags & AGES_VSM_CFG_CULL_DYNAMIC_TIGHTLY) != 0;
    const bool key_changed = memcmp(entry->key_direction, light.direction, sizeof entry->key_direction) != 0 ||
                             entry->key_first_level != first;
    memcpy(entry->key_direction, light.direction, sizeof entry->key_direction);
    entry->key_first_level = first;
    update_entry_state(entry, key_changed, force, receiver_mask);
    entry->origin[0] = entry->origin[1] = entry->origin[2] = 0.0;
    entry->radius = -1.0;  // clipmaps are unbounded

    // Snap the camera to the coarsest level's grid, in light space.
    const D3 view_center = transform_point(world_origin, world_to_light, nullptr);
    const double last_radius = level_radius(last);
    const double last_units_x = round_half_up(view_center.x / last_radius);
    const double last_units_y = round_half_up(view_center.y / last_radius);

    for (uint32_t i = 0; i < count; ++i) {
        CacheMap* m = &entry->maps()[i];
        const int32_t level = first + static_cast<int32_t>(i);
        const double radius = level_radius(level);
        const double half_dim = 2.0 * radius;

        const double units_x = round_half_up(view_center.x / radius);
        const double units_y = round_half_up(view_center.y / radius);
        const D3 snapped = d3(units_x * radius, units_y * radius, view_center.z);
        const D3 world_center = transform_point(snapped, light_to_world, nullptr);

        const int64_t corner_x = -static_cast<int64_t>(units_x) + 2;
        const int64_t corner_y = static_cast<int64_t>(units_y) + 2;
        // Offset of this level's corner relative to the coarsest level's snapped
        // origin, in this level's radii.
        const double ratio = __builtin_ldexp(1.0, last - level);
        const int64_t relative_x = corner_x + static_cast<int64_t>(last_units_x * ratio);
        const int64_t relative_y = corner_y - static_cast<int64_t>(last_units_y * ratio);

        double radius_z = radius * config.clipmap_z_range_scale;
        // World position offset (vertex animation) is disabled beyond this distance.
        const double wpo_threshold = __builtin_pow(2.0, 2.0 * __builtin_ceil(static_cast<double>(level - 3) - bias));
        update_clipmap_level(m, entry->rendered_frame, corner_x * kPagesPerRadius, corner_y * kPagesPerRadius, radius,
                             view_center.z, radius_z, wpo_threshold);

        const double delta_z = view_center.z - m->view_center_z;
        radius_z = m->view_radius_z;
        const double culling_end = level_radius(level - bias);
        m->depth_cull_min = 0.0;
        m->depth_cull_max = FLT_MAX;
        M4 view_to_clip;
        if (force && cull_tightly) {
            const double range = culling_end + radius_z;
            view_to_clip = reversed_z_ortho(half_dim, half_dim, 1.0 / range, radius_z);
        } else {
            view_to_clip = reversed_z_ortho(half_dim, half_dim, 0.5 / radius_z, radius_z + delta_z);
            if (receiver_mask && cull_tightly)
                m->depth_cull_min = transform_point(d3(0, 0, culling_end), view_to_clip, nullptr).z;
        }

        const D3 pre_view_translation = neg(world_center);
        const M4 tw_to_uv = mul(mul(mul(world_to_light, view_to_clip), scale4(0.5, -0.5, 1.0)),
                                translate4(d3(0.5, 0.5, 0.0)));

        ProjectionRecord r = default_projection_record();
        store_flat(view_to_clip, r.shadow_view_to_clip);
        store_flat(tw_to_uv, r.translated_world_to_shadow_uv);
        store_flat(inverse(tw_to_uv), r.shadow_uv_to_translated_world);
        store_flat(inverse(transpose(tw_to_uv)), r.translated_world_to_shadow_uv_normal);
        r.light_direction[0] = -light.direction[0];
        r.light_direction[1] = -light.direction[1];
        r.light_direction[2] = -light.direction[2];
        r.light_type = AGES_VSM_LIGHT_DIRECTIONAL;
        split_double(pre_view_translation.x, &r.pre_view_translation_high[0], &r.pre_view_translation_low[0]);
        split_double(pre_view_translation.y, &r.pre_view_translation_high[1], &r.pre_view_translation_low[1]);
        split_double(pre_view_translation.z, &r.pre_view_translation_high[2], &r.pre_view_translation_low[2]);
        r.resolution_lod_bias = static_cast<float>(bias);
        const D3 origin_offset = add(world_origin, pre_view_translation);
        r.clipmap_world_origin_offset[0] = static_cast<float>(origin_offset.x);
        r.clipmap_world_origin_offset[1] = static_cast<float>(origin_offset.y);
        r.clipmap_world_origin_offset[2] = static_cast<float>(origin_offset.z);
        r.light_source_radius = light.source_radius;
        r.clipmap_corner_relative_offset[0] = static_cast<int32_t>(relative_x);
        r.clipmap_corner_relative_offset[1] = static_cast<int32_t>(relative_y);
        const uint32_t remaining = count - i;
        r.clipmap_level_packed = pack_clipmap_level(first, i, remaining);
        r.packed_culling_view_id = pack_culling_view_id(0, view_slot);
        r.flags = entry->uncached ? kProjFlagUncached : 0u;
        const int32_t coarse_first = config.clipmap_first_coarse_level;
        if (coarse_first != -1 &&
            ((level >= coarse_first && level <= config.clipmap_last_coarse_level) || remaining == 1))
            r.flags |= kProjFlagCoarseClipLevel;
        if (receiver_mask) r.flags |= kProjFlagUseReceiverMask;
        if (config.mark_coarse_pages_directional == 2) r.flags |= kProjFlagForceCacheDynamicCoarse;
        r.clipmap_wpo_disable_distance_sq = static_cast<float>(wpo_threshold);
        r.texel_dither_scale = light.texel_dither_scale;
        r.light_id = static_cast<int32_t>(light_slot);
        m->record = r;

        m->tw_to_clip = mul(world_to_light, view_to_clip);
        m->pre_view_translation = pre_view_translation;
        m->lod_scale = 0.5 * __builtin_fabs(view_to_clip.m[0][0]) * AGES_VSM_VIRTUAL_RESOLUTION;
        m->range_cull_distance = 0.0;
    }
}

}  // namespace vsm
}  // namespace ages
