// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowSceneRenderer.cpp
// Original: Engine/Source/Runtime/Renderer/Private/ShadowSetup.cpp
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/vsm_local.h"

#include "ages/core/dmath.hpp"

namespace ages {
namespace vsm {

namespace {

constexpr uint32_t kLastMip = AGES_VSM_MAX_MIP_LEVELS - 1u;

// Cube faces along the world axes; the index is shared with the kernels.
const double kFaceDirections[kCubeFaces][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
const double kFaceUps[kCubeFaces][3] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};

// Projection scale: 1 for a cube face, cot(half angle) for a spot cone.
double projection_scale(const ages_vsm_light_desc& light)
{
    if (light.type == AGES_VSM_LIGHT_POINT) return 1.0;
    const double angle = clamp(light.outer_cone_angle, 0.001, 89.0 * (3.14159265358979323846 / 180.0));
    return __builtin_cos(angle) / __builtin_sin(angle);
}

M4 reversed_z_perspective(double scale, double near_plane, double far_plane)
{
    M4 m = zero4();
    m.m[0][0] = scale;
    m.m[1][1] = scale;
    m.m[2][2] = near_plane / (near_plane - far_plane);
    m.m[2][3] = 1.0;
    m.m[3][2] = -far_plane * near_plane / (near_plane - far_plane);
    return m;
}

M4 from_columns(D3 x, D3 y, D3 z)
{
    M4 m = identity4();
    m.m[0][0] = x.x, m.m[1][0] = x.y, m.m[2][0] = x.z;
    m.m[0][1] = y.x, m.m[1][1] = y.y, m.m[2][1] = y.z;
    m.m[0][2] = z.x, m.m[1][2] = z.y, m.m[2][2] = z.z;
    return m;
}

M4 world_to_map_view(const SetupParams& params, const ages_vsm_light_desc& light, uint32_t face)
{
    if (light.type == AGES_VSM_LIGHT_POINT) {
        const double sign = space_sign(*params.space);
        const D3 forward = d3(kFaceDirections[face]);
        const D3 right = mul(cross(d3(kFaceUps[face]), forward), sign);
        const D3 up = mul(cross(forward, right), sign);
        return from_columns(right, neg(up), forward);
    }
    const D3 direction = d3(light.direction);
    D3 right, up;
    light_basis(*params.space, direction, &right, &up);
    return from_columns(neg(up), right, direction);
}

}  // namespace

uint32_t local_view_mip(const SetupParams& params, const ages_vsm_view_desc& view, const ages_vsm_light_desc& light,
                        double res_bias)
{
    // World size of one view pixel as a function of forward distance.
    const double width = max_d(view.viewport_width, 1.0);
    const double height = max_d(view.viewport_height, 1.0);
    const double radius_x = (2.0 / width) / max_d(__builtin_fabs(view.view_to_clip[0]), 1e-12);
    const double radius_y = (2.0 / height) / max_d(__builtin_fabs(view.view_to_clip[5]), 1e-12);
    const double min_radius = min_d(radius_x, radius_y);
    const double scale = __builtin_fabs(view.view_to_clip[11]) * min_radius;
    const double offset = __builtin_fabs(view.view_to_clip[15]) * min_radius;

    const double view_z = dot(sub(d3(light.position), d3(view.origin)), view_forward(view));
    const double depth = max_d(0.0, view_z - light.radius);
    const double radius_world = depth * scale + offset;
    const double footprint = radius_world * (projection_scale(light) * AGES_VSM_VIRTUAL_RESOLUTION) / light.radius;

    double level = __builtin_floor(__builtin_log2(footprint) + res_bias + params.global_lod_bias);
    if (!(level > 0.0)) level = 0.0;  // also catches log2(0)
    uint32_t mip = level >= kLastMip ? kLastMip : static_cast<uint32_t>(level);
    if (params.config->mip_mode_local == 1) mip &= ~1u;
    else if (params.config->mip_mode_local == 2) mip |= 1u;
    return mip < kLastMip ? mip : kLastMip;
}

void local_setup(const SetupParams& params, CacheEntry* entry, const ages_vsm_light_desc& light, uint32_t min_mip,
                 double res_bias, uint32_t light_slot, uint32_t view_slot)
{
    const ages_vsm_config& config = *params.config;
    const bool distant = config.distant_light_mode == 2 || (config.distant_light_mode == 1 && min_mip == kLastMip);
    const bool force = !params.cache_enabled || (light.flags & AGES_VSM_LIGHT_FORCE_INVALIDATE) != 0 ||
                       entry->transient || ((config.flags & AGES_VSM_CFG_FORCE_INVALIDATE_LOCAL) != 0 && !distant);
    const bool receiver_mask = (config.flags & AGES_VSM_CFG_RECEIVER_MASK_LOCAL) != 0;

    float direction[3] = {0.0f, 0.0f, 0.0f};
    if (light.type == AGES_VSM_LIGHT_SPOT) memcpy(direction, light.direction, sizeof direction);
    const bool key_changed = memcmp(entry->key_direction, direction, sizeof direction) != 0 ||
                             memcmp(entry->key_position, light.position, sizeof entry->key_position) != 0 ||
                             entry->key_distant != (distant ? 1u : 0u);
    memcpy(entry->key_direction, direction, sizeof direction);
    memcpy(entry->key_position, light.position, sizeof entry->key_position);
    entry->key_distant = distant ? 1u : 0u;
    update_entry_state(entry, key_changed, force, receiver_mask);
    memcpy(entry->origin, light.position, sizeof entry->origin);
    entry->radius = light.radius;
    // A distant light that is due for its periodic refresh.
    if (distant && entry->scheduled_frame == static_cast<int32_t>(params.frame_number)) entry->invalidate();

    const double scale = projection_scale(light);
    const double far_plane = light.radius;
    const double near_plane = min_d(0.01 / params.space->meters_per_unit, 0.5 * far_plane);
    const M4 view_to_clip = reversed_z_perspective(scale, near_plane, far_plane);
    const D3 pre_view_translation = neg(d3(light.position));

    for (uint32_t face = 0; face < entry->map_count; ++face) {
        CacheMap* m = &entry->maps()[face];
        update_map(m, entry->rendered_frame);

        const M4 world_to_view = world_to_map_view(params, light, face);
        const M4 tw_to_clip = mul(world_to_view, view_to_clip);
        const M4 tw_to_uv = mul(mul(tw_to_clip, scale4(0.5, -0.5, 1.0)), translate4(d3(0.5, 0.5, 0.0)));

        ProjectionRecord r = default_projection_record();
        store_flat(view_to_clip, r.shadow_view_to_clip);
        store_flat(tw_to_uv, r.translated_world_to_shadow_uv);
        store_flat(inverse(tw_to_uv), r.shadow_uv_to_translated_world);
        store_flat(inverse(transpose(tw_to_uv)), r.translated_world_to_shadow_uv_normal);
        r.light_type = static_cast<uint32_t>(light.type);
        split_double(pre_view_translation.x, &r.pre_view_translation_high[0], &r.pre_view_translation_low[0]);
        split_double(pre_view_translation.y, &r.pre_view_translation_high[1], &r.pre_view_translation_low[1]);
        split_double(pre_view_translation.z, &r.pre_view_translation_high[2], &r.pre_view_translation_low[2]);
        r.light_radius = light.radius;
        r.resolution_lod_bias = static_cast<float>(res_bias);
        r.light_source_radius = light.source_radius;
        r.clipmap_level_packed = kNotAClipmap;
        r.packed_culling_view_id = pack_culling_view_id(0, view_slot);
        r.flags = entry->uncached ? kProjFlagUncached : 0u;
        if (receiver_mask) r.flags |= kProjFlagUseReceiverMask;
        if (config.mark_coarse_pages_local == 2) r.flags |= kProjFlagForceCacheDynamicCoarse;
        r.texel_dither_scale = light.texel_dither_scale;
        r.min_mip_level = min_mip;
        r.light_id = static_cast<int32_t>(light_slot);
        m->record = r;

        m->tw_to_clip = tw_to_clip;
        m->pre_view_translation = pre_view_translation;
        m->lod_scale = 0.5 * scale * AGES_VSM_VIRTUAL_RESOLUTION;
        m->range_cull_distance = light.radius;
        m->depth_cull_min = 0.0;
        m->depth_cull_max = FLT_MAX;
    }
}

double local_light_res_bias(const ages_vsm_config& config, const Light& l)
{
    return interpolate_resolution_bias(config.resolution_lod_bias_local, config.resolution_lod_bias_local_moving,
                                       l.mobility) +
           l.desc.resolution_lod_bias;
}

}  // namespace vsm
}  // namespace ages
