// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Configuration: defaults converted to host units, validation, resource sizes.
#include "src/vsm_context.h"

namespace ages {
namespace vsm {

namespace {

constexpr uint32_t kKnownFlags = (AGES_VSM_CFG_INVALIDATE_RADIUS_CULL << 1) - 1u;

// A level of the reference's centimetre clipmap, in host units.
int32_t convert_level(int32_t cm_level, double meters_per_unit)
{
    return static_cast<int32_t>(round_half_up(cm_level + 1.0 + __builtin_log2(0.01 / meters_per_unit))) - 1;
}

// False for NaN.
template <class T, class L, class H>
bool in_range(T v, L lo, H hi)
{
    return v >= static_cast<T>(lo) && v <= static_cast<T>(hi);
}

bool same_layout(const ages_vsm_resource_desc& a, const ages_vsm_resource_desc& b)
{
    return a.pool_width == b.pool_width && a.pool_height == b.pool_height && a.pool_slices == b.pool_slices &&
           a.hzb_width == b.hzb_width && a.hzb_height == b.hzb_height && a.hzb_slices == b.hzb_slices;
}

}  // namespace

void default_config(const ages_space& space, ages_vsm_config* out)
{
    ages_vsm_config c;
    memset(&c, 0, sizeof c);
    c.size = sizeof c;
    c.version = AGES_VSM_CONFIG_VERSION;
    // Receiver masks and HZB occlusion stay off until their kernels exist.
    c.flags = AGES_VSM_CFG_CACHE | AGES_VSM_CFG_STATIC_SEPARATE | AGES_VSM_CFG_DYNAMIC_RESOLUTION |
              AGES_VSM_CFG_CULL_BACKFACING_PIXELS | AGES_VSM_CFG_CULL_DYNAMIC_TIGHTLY |
              AGES_VSM_CFG_ALLOCATE_VIA_LRU | AGES_VSM_CFG_INVALIDATE_RADIUS_CULL;
    c.max_physical_pages = 2048;
    c.max_texture_dim = 16384;
    const double mpu = space.meters_per_unit;
    c.clipmap_first_level = convert_level(6, mpu);
    c.clipmap_last_level = convert_level(22, mpu);
    c.clipmap_first_coarse_level = convert_level(15, mpu);
    c.clipmap_last_coarse_level = convert_level(18, mpu);
    if (c.clipmap_first_coarse_level == -1) c.clipmap_first_coarse_level = -2;  // -1 means "none"
    c.mark_coarse_pages_directional = 2;
    c.mark_coarse_pages_local = 2;
    c.mip_mode_local = 0;
    c.distant_light_mode = 1;
    c.deferred_invalidation_budget = -1;
    c.max_page_age_frames = 1000;
    c.max_light_age_frames = 10;
    c.frames_static_threshold = 100;
    c.light_active_frame_count = 10;
    c.min_camera_viewport_width = 0;
    c.clipmap_z_range_scale = 1000.0f;
    c.resolution_lod_bias_local_moving = 1.0f;
    c.dynamic_res_max_lod_bias = 2.0f;
    c.dynamic_res_max_page_pool_load = 0.85f;
    c.coarse_page_pixel_threshold_dynamic = 16.0f;
    c.coarse_page_pixel_threshold_static = 1.0f;
    c.coarse_page_pixel_threshold_dynamic_cluster = 4.0f;
    c.normal_bias = 0.5f;
    c.screen_ray_length = 0.015f;
    c.smrt_ray_count_local = 7;
    c.smrt_samples_per_ray_local = 8;
    c.smrt_extrapolate_max_slope_local = 0.05f;
    c.smrt_texel_dither_scale_local = 2.0f;
    c.smrt_max_slope_bias_local = 50.0f;
    c.smrt_max_ray_angle_from_light = 0.03f;
    c.smrt_ray_count_directional = 7;
    c.smrt_samples_per_ray_directional = 8;
    c.smrt_extrapolate_max_slope_directional = 5.0f;
    c.smrt_texel_dither_scale_directional = 2.0f;
    c.smrt_ray_length_scale_directional = 1.5f;
    c.smrt_adaptive_ray_count = 1;
    *out = c;
}

bool valid_config(const ages_vsm_config& c)
{
    const bool dim_ok = c.max_texture_dim >= 2048 && c.max_texture_dim <= 32768 &&
                        (c.max_texture_dim & (c.max_texture_dim - 1u)) == 0;
    const bool coarse_ok = c.clipmap_first_coarse_level == -1 ||
                           (in_range(c.clipmap_first_coarse_level, -32, 62) &&
                            in_range(c.clipmap_last_coarse_level, -32, 62));
    return c.size == sizeof c && c.version == AGES_VSM_CONFIG_VERSION && !(c.flags & ~kKnownFlags) && dim_ok &&
           c.max_physical_pages >= 1 && c.max_physical_pages <= (1u << 18) &&
           in_range(c.clipmap_first_level, -32, 62) && in_range(c.clipmap_last_level, c.clipmap_first_level, 62) &&
           c.clipmap_last_level - c.clipmap_first_level < static_cast<int32_t>(kMaxMapsPerEntry) && coarse_ok &&
           in_range(c.clipmap_last_coarse_level, -32, 62) && in_range(c.mark_coarse_pages_directional, 0, 2) &&
           in_range(c.mark_coarse_pages_local, 0, 2) && in_range(c.mip_mode_local, 0, 2) &&
           in_range(c.distant_light_mode, 0, 2) && c.deferred_invalidation_budget >= -1 &&
           c.light_active_frame_count <= (1u << 20) && c.min_camera_viewport_width <= 65536 &&
           in_range(c.clipmap_z_range_scale, 2.0f, 1e6f) && in_range(c.resolution_lod_bias_directional, -16, 16) &&
           in_range(c.resolution_lod_bias_directional_moving, -16, 16) &&
           in_range(c.resolution_lod_bias_local, -16, 16) && in_range(c.resolution_lod_bias_local_moving, -16, 16) &&
           in_range(c.dynamic_res_max_lod_bias, 0, 16) && in_range(c.dynamic_res_max_page_pool_load, 0, 1) &&
           in_range(c.coarse_page_pixel_threshold_dynamic, 0, 1e9f) &&
           in_range(c.coarse_page_pixel_threshold_static, 0, 1e9f) &&
           in_range(c.coarse_page_pixel_threshold_dynamic_cluster, 0, 1e9f) && in_range(c.normal_bias, 0, 1e6f) &&
           in_range(c.screen_ray_length, 0, 1e6f) && in_range(c.smrt_ray_count_local, 0, 64) &&
           in_range(c.smrt_samples_per_ray_local, 0, 64) && in_range(c.smrt_extrapolate_max_slope_local, 0, 1e6f) &&
           in_range(c.smrt_texel_dither_scale_local, 0, 1e6f) && in_range(c.smrt_max_slope_bias_local, 0, 1e9f) &&
           in_range(c.smrt_max_ray_angle_from_light, 1e-4f, 1.5f) && in_range(c.smrt_ray_count_directional, 0, 64) &&
           in_range(c.smrt_samples_per_ray_directional, 0, 64) &&
           in_range(c.smrt_extrapolate_max_slope_directional, 0, 1e6f) &&
           in_range(c.smrt_texel_dither_scale_directional, 0, 1e6f) &&
           in_range(c.smrt_ray_length_scale_directional, 0, 1e6f) && c.smrt_adaptive_ray_count <= 1;
}

void refresh_resources(ages_plugin_ctx* ctx)
{
    ages_vsm_resource_desc d;
    memset(&d, 0, sizeof d);
    describe_resources(ctx->config, ctx->needs, &d);
    d.size = sizeof d;
    d.version = AGES_VSM_RESOURCE_DESC_VERSION;
    d.generation = ctx->resources.generation;
    d.flags = ctx->resources.flags;
    ages_vsm_resource_desc& cur = ctx->resources;
    if (cur.generation != 0 && memcmp(&d, &cur, sizeof d) == 0) return;

    // A new pool starts empty: so must the cache.
    const bool drop = cur.generation == 0 || !same_layout(d, cur);
    // Flags accumulate until the host has been told about a generation.
    const uint32_t pending = cur.generation != ctx->reported_generation ? cur.flags : 0u;
    d.generation = cur.generation + 1u;
    d.flags = pending | (drop ? AGES_VSM_RES_DROP_GPU_CACHE : 0u);
    if (drop) ctx->drop_all = 1;
    cur = d;
}

ages_result AGES_CALL config_defaults(ages_plugin_ctx* ctx, ages_vsm_config* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_config(ctx->space, out);
    return AGES_OK;
}

ages_result AGES_CALL set_config(ages_plugin_ctx* ctx, const ages_vsm_config* config)
{
    if (!ctx || !config) return AGES_ERR_INVALID_ARG;
    if (config->size != sizeof *config || config->version != AGES_VSM_CONFIG_VERSION) return AGES_ERR_VERSION;
    if (!valid_config(*config)) return AGES_ERR_INVALID_ARG;
    if (ctx->stage != kIdle) return AGES_ERR_STATE;
    ctx->config = *config;
    ctx->config._pad0 = 0;
    // Sizes may shrink again; the next frame re-establishes what it needs.
    ctx->needs.full_maps = 0;
    ctx->needs.directional_maps = 0;
    refresh_resources(ctx);
    return AGES_OK;
}

ages_result AGES_CALL get_config(ages_plugin_ctx* ctx, ages_vsm_config* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    *out = ctx->config;
    return AGES_OK;
}

ages_result AGES_CALL get_resource_desc(ages_plugin_ctx* ctx, ages_vsm_resource_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    *out = ctx->resources;
    return AGES_OK;
}

}  // namespace vsm
}  // namespace ages
