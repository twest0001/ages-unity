// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Components/SkyAtmosphereComponent.cpp,
//             ExponentialHeightFogComponent.cpp, VolumetricCloudComponent.cpp, LocalFogVolumeComponent.cpp,
//             DirectionalLightComponent.cpp;
//           Engine/Source/Runtime/Engine/Classes/Components/SkyAtmosphereComponent.h,
//             ExponentialHeightFogComponent.h, VolumetricCloudComponent.h, LocalFogVolumeComponent.h,
//             DirectionalLightComponent.h; Engine/Source/Runtime/Engine/Public/Rendering/ExponentialHeightFogData.h;
//           Engine/Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp, VolumetricFog.cpp,
//             VolumetricCloudRendering.cpp, VolumetricRenderTarget.cpp, LocalFogVolumeRendering.cpp
//             (console variable defaults and clamps)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* UE's component and console-variable defaults, converted to the API's units
 * (fog: UE stores value/1000 per cm, so per metre = UI value x 0.1; cm
 * distances / 100), and the matching clamps. */
#include <string.h>

#include "epic/sky_epic_private.h"

#define AGES_SKY_PI 3.14159265358979323846f

static ages_sky_rgb rgb(float r, float g, float b)
{
    const ages_sky_rgb c = {r, g, b};
    return c;
}

/* ---- quality: console variables --------------------------------------------- */

void ages_sky_epic_default_quality(ages_sky_quality* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SKY_QUALITY_VERSION;
    out->features = AGES_SKY_FEATURE_ALL;
    /* r.SkyAtmosphere.FastSkyLUT 1, AerialPerspectiveLUT.FastApplyOnOpaque 1,
     * SampleLightShadowmap 1, DistantSkyLightLUT 1, AerialPerspective.DepthTest 1,
     * PER_PIXEL_NOISE 1 on the ray-marched sky. */
    out->atmosphere_flags = AGES_SKY_ATMO_FAST_SKY_LUT | AGES_SKY_ATMO_FAST_AP_ON_OPAQUE | AGES_SKY_ATMO_PER_PIXEL_NOISE |
                            AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW | AGES_SKY_ATMO_DISTANT_SKY_LIGHT | AGES_SKY_ATMO_AP_DEPTH_TEST;
    out->transmittance_lut_width = 256;
    out->transmittance_lut_height = 64;
    out->multi_scattering_lut_width = 32;
    out->multi_scattering_lut_height = 32;
    out->sky_view_lut_width = 192;
    out->sky_view_lut_height = 104;
    out->ap_volume_width = 32;
    out->ap_volume_depth_slices = 16;
    out->ap_volume_depth_km = 96.0f;
    out->ap_sample_count_max_per_slice = 2.0f;
    out->sample_count_min = 2.0f;
    out->sample_count_max = 32.0f;
    out->distance_to_sample_count_max_km = 150.0f;
    out->fast_sky_sample_count_min = 4.0f;
    out->fast_sky_sample_count_max = 32.0f;
    out->fast_sky_distance_to_sample_count_max_km = 150.0f;
    out->transmittance_lut_sample_count = 10.0f;
    out->multi_scattering_lut_sample_count = 15.0f;
    out->distant_sky_light_altitude_km = 6.0f;

    out->fog_flags = AGES_SKY_VFOG_TEMPORAL_REPROJECTION | AGES_SKY_VFOG_JITTER | AGES_SKY_VFOG_EMISSIVE |
                     AGES_SKY_VFOG_CONSERVATIVE_DEPTH | AGES_SKY_VFOG_LOCAL_LIGHTS | AGES_SKY_VFOG_LOCAL_LIGHT_SHADOWS;
    out->fog_grid_pixel_size = 16;
    out->fog_grid_size_z = 64;
    out->fog_depth_distribution_scale = 32.0f;
    out->fog_history_weight = 0.9f;
    out->fog_history_miss_supersample_count = 4;
    out->fog_inverse_squared_light_distance_bias_scale = 1.0f;
    out->fog_light_soft_fading = 0.0f;
    out->fog_grid_center_offset_from_depth_buffer = 0.5f;
    out->fog_offset_threshold_to_accept_depth_buffer_offset = 1.0f;

    out->cloud_flags = AGES_SKY_CLOUD_AERIAL_PERSPECTIVE | AGES_SKY_CLOUD_DISTANT_SKY_LIGHT |
                       AGES_SKY_CLOUD_ATMOSPHERIC_LIGHTS | AGES_SKY_CLOUD_APPLY_FOG_LATE |
                       AGES_SKY_CLOUD_SHADOW_SNAP_TO_PIXEL | AGES_SKY_CLOUD_SKY_AO_FILTERING;
    out->cloud_rt_mode = AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT;
    out->cloud_upsampling_mode = 4;
    out->cloud_sample_min_count = 2;
    out->cloud_sample_clamp_count = 2147483647u;
    out->cloud_step_size_on_zero_conservative_density = 1;
    out->cloud_distance_to_sample_max_count_km = 15.0f;
    out->cloud_view_ray_sample_max_count = 768.0f;
    out->cloud_reflection_ray_sample_max_count = 80.0f;
    out->cloud_shadow_view_ray_sample_max_count = 80.0f;
    out->cloud_shadow_reflection_ray_sample_max_count = 24.0f;
    out->cloud_shadow_map_max_resolution = 2048;
    out->cloud_shadow_map_snap_length_km = 20.0f;
    out->cloud_shadow_map_ray_sample_max_count = 128.0f;
    out->cloud_shadow_map_ray_sample_horizon_multiplier = 2.0f;
    out->cloud_shadow_map_light_distance_override_km = 0.0f;
    out->cloud_shadow_map_spatial_filtering = 1;
    out->cloud_shadow_temporal_new_frame_weight = 1.0f;
    out->cloud_shadow_temporal_cut_history_rad = 10.0f * (AGES_SKY_PI / 180.0f);
    out->cloud_sky_ao_max_resolution = 2048;
    out->cloud_sky_ao_snap_length_km = 20.0f;
    out->cloud_sky_ao_trace_sample_count = 10;
    out->cloud_uv_noise_sample_acceptance_weight = 20.0f;
    out->cloud_min_distance_km_to_enable_reprojection = 0.0f;
    out->cloud_min_distance_km_to_disable_disocclusion = 5.0f;
    out->cloud_local_lights_shadow_sample_count = 12.0f;

    out->local_fog_flags = AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG;
    out->local_fog_tile_pixel_size = 128;
    out->local_fog_tile_max_instance_count = 32;
    out->local_fog_global_start_distance_m = 10.0f; /* r.LocalFogVolume.GlobalStartDistance 1000 cm */
    out->local_fog_max_density_into_volumetric_fog = 0.01f;
}

void ages_sky_epic_clamp_quality(ages_sky_quality* q)
{
    q->features &= AGES_SKY_FEATURE_ALL;
    /* LUT resolutions are at least 4 (ValidateLUTResolution); the upper bounds only keep allocations sane. */
    q->transmittance_lut_width = ages_sky_epic_clampu(q->transmittance_lut_width, 4, 4096);
    q->transmittance_lut_height = ages_sky_epic_clampu(q->transmittance_lut_height, 4, 4096);
    q->multi_scattering_lut_width = ages_sky_epic_clampu(q->multi_scattering_lut_width, 4, 1024);
    q->multi_scattering_lut_height = ages_sky_epic_clampu(q->multi_scattering_lut_height, 4, 1024);
    q->sky_view_lut_width = ages_sky_epic_clampu(q->sky_view_lut_width, 4, 4096);
    q->sky_view_lut_height = ages_sky_epic_clampu(q->sky_view_lut_height, 4, 4096);
    q->ap_volume_width = ages_sky_epic_clampu(q->ap_volume_width, 4, 512);
    q->ap_volume_depth_slices = ages_sky_epic_clampu(q->ap_volume_depth_slices, 4, 512);
    q->ap_volume_depth_km = ages_sky_epic_clampf(q->ap_volume_depth_km, 1.0f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->ap_sample_count_max_per_slice = ages_sky_epic_clampf(q->ap_sample_count_max_per_slice, 1.0f, 64.0f);
    q->sample_count_min = ages_sky_epic_clampf(q->sample_count_min, 1.0f, 1024.0f);
    q->sample_count_max = ages_sky_epic_clampf(q->sample_count_max, q->sample_count_min, 1024.0f);
    q->distance_to_sample_count_max_km = ages_sky_epic_clampf(q->distance_to_sample_count_max_km, 1e-4f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->fast_sky_sample_count_min = ages_sky_epic_clampf(q->fast_sky_sample_count_min, 1.0f, 1024.0f);
    q->fast_sky_sample_count_max = ages_sky_epic_clampf(q->fast_sky_sample_count_max, q->fast_sky_sample_count_min, 1024.0f);
    q->fast_sky_distance_to_sample_count_max_km =
        ages_sky_epic_clampf(q->fast_sky_distance_to_sample_count_max_km, 1e-4f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->transmittance_lut_sample_count = ages_sky_epic_clampf(q->transmittance_lut_sample_count, 1.0f, 1024.0f);
    q->multi_scattering_lut_sample_count = ages_sky_epic_clampf(q->multi_scattering_lut_sample_count, 1.0f, 1024.0f);
    q->distant_sky_light_altitude_km = ages_sky_epic_clampf(q->distant_sky_light_altitude_km, 0.0f, 10000.0f);

    q->fog_grid_pixel_size = ages_sky_epic_clampu(q->fog_grid_pixel_size, 1, 1024);
    q->fog_grid_size_z = ages_sky_epic_clampu(q->fog_grid_size_z, 1, 2048);
    q->fog_depth_distribution_scale = ages_sky_epic_clampf(q->fog_depth_distribution_scale, 0.01f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->fog_history_weight = ages_sky_epic_clampf(q->fog_history_weight, 0.0f, 1.0f);
    /* GetVolumetricFogHistoryMissSupersampleCount: 1, 4, 8 or 16. */
    q->fog_history_miss_supersample_count = q->fog_history_miss_supersample_count <= 1   ? 1
                                            : q->fog_history_miss_supersample_count <= 4 ? 4
                                            : q->fog_history_miss_supersample_count <= 8 ? 8
                                                                                         : 16;
    q->fog_inverse_squared_light_distance_bias_scale =
        ages_sky_epic_clampf(q->fog_inverse_squared_light_distance_bias_scale, 0.0f, 1e6f);
    q->fog_light_soft_fading = ages_sky_epic_clampf(q->fog_light_soft_fading, 0.0f, 1e6f);
    q->fog_grid_center_offset_from_depth_buffer = ages_sky_epic_clampf(q->fog_grid_center_offset_from_depth_buffer, -1.0f, 1e3f);
    q->fog_offset_threshold_to_accept_depth_buffer_offset =
        ages_sky_epic_clampf(q->fog_offset_threshold_to_accept_depth_buffer_offset, -1e3f, 1e3f);

    q->cloud_rt_mode = ages_sky_epic_clampu(q->cloud_rt_mode, 0, 3);
    q->cloud_upsampling_mode = ages_sky_epic_clampu(q->cloud_upsampling_mode, 0, 4);
    q->cloud_sample_min_count = ages_sky_epic_clampu(q->cloud_sample_min_count, 0, 65536);
    q->cloud_sample_clamp_count = ages_sky_epic_clampu(q->cloud_sample_clamp_count, 1, 2147483647u);
    q->cloud_distance_to_sample_max_count_km = ages_sky_epic_clampf(q->cloud_distance_to_sample_max_count_km, 0.01f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->cloud_view_ray_sample_max_count = ages_sky_epic_clampf(q->cloud_view_ray_sample_max_count, 1.0f, 65536.0f);
    q->cloud_reflection_ray_sample_max_count = ages_sky_epic_clampf(q->cloud_reflection_ray_sample_max_count, 1.0f, 65536.0f);
    q->cloud_shadow_view_ray_sample_max_count = ages_sky_epic_clampf(q->cloud_shadow_view_ray_sample_max_count, 1.0f, 65536.0f);
    q->cloud_shadow_reflection_ray_sample_max_count =
        ages_sky_epic_clampf(q->cloud_shadow_reflection_ray_sample_max_count, 1.0f, 65536.0f);
    q->cloud_shadow_map_max_resolution = ages_sky_epic_clampu(q->cloud_shadow_map_max_resolution, 4, 8192);
    q->cloud_shadow_map_snap_length_km = ages_sky_epic_clampf(q->cloud_shadow_map_snap_length_km, 1e-3f, 10000.0f);
    q->cloud_shadow_map_ray_sample_max_count = ages_sky_epic_clampf(q->cloud_shadow_map_ray_sample_max_count, 4.0f, 65536.0f);
    q->cloud_shadow_map_ray_sample_horizon_multiplier =
        ages_sky_epic_clampf(q->cloud_shadow_map_ray_sample_horizon_multiplier, 0.0f, 1000.0f);
    q->cloud_shadow_map_light_distance_override_km =
        ages_sky_epic_clampf(q->cloud_shadow_map_light_distance_override_km, 0.0f, 100000.0f); /* AGES-AXIS-OK: clamp upper bound, not a unit conversion */
    q->cloud_shadow_map_spatial_filtering = ages_sky_epic_clampu(q->cloud_shadow_map_spatial_filtering, 0, 4);
    q->cloud_shadow_temporal_new_frame_weight = ages_sky_epic_clampf(q->cloud_shadow_temporal_new_frame_weight, 0.0f, 1.0f);
    q->cloud_shadow_temporal_cut_history_rad =
        ages_sky_epic_clampf(q->cloud_shadow_temporal_cut_history_rad, 0.0f, AGES_SKY_PI);
    q->cloud_sky_ao_max_resolution = ages_sky_epic_clampu(q->cloud_sky_ao_max_resolution, 4, 8192);
    q->cloud_sky_ao_snap_length_km = ages_sky_epic_clampf(q->cloud_sky_ao_snap_length_km, 1e-3f, 10000.0f);
    q->cloud_sky_ao_trace_sample_count = ages_sky_epic_clampu(q->cloud_sky_ao_trace_sample_count, 1, 1024);
    q->cloud_uv_noise_sample_acceptance_weight = ages_sky_epic_clampf(q->cloud_uv_noise_sample_acceptance_weight, 0.0f, 1e6f);
    q->cloud_min_distance_km_to_enable_reprojection =
        ages_sky_epic_clampf(q->cloud_min_distance_km_to_enable_reprojection, 0.0f, 1e6f);
    q->cloud_min_distance_km_to_disable_disocclusion =
        ages_sky_epic_clampf(q->cloud_min_distance_km_to_disable_disocclusion, 0.0f, 1e6f);
    q->cloud_local_lights_shadow_sample_count = ages_sky_epic_clampf(q->cloud_local_lights_shadow_sample_count, 0.0f, 1024.0f);

    q->local_fog_tile_pixel_size = ages_sky_epic_clampu(q->local_fog_tile_pixel_size, 8, 4096);
    q->local_fog_tile_max_instance_count =
        ages_sky_epic_clampu(q->local_fog_tile_max_instance_count, 1, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW);
    q->local_fog_global_start_distance_m = ages_sky_epic_clampf(q->local_fog_global_start_distance_m, 0.0f, 1e9f);
    q->local_fog_max_density_into_volumetric_fog =
        ages_sky_epic_clampf(q->local_fog_max_density_into_volumetric_fog, 0.0f, 1e6f);
}

/* ---- sky atmosphere component ------------------------------------------------ */

void ages_sky_epic_default_atmosphere(ages_sky_atmosphere* out)
{
    /* All distances are km and scattering/absorption coefficients 1/km. */
    const float rayleigh_raw[3] = {0.005802f, 0.013558f, 0.033100f};
    const float absorption_raw[3] = {0.000650f, 0.001881f, 0.000085f};
    const float rayleigh_inv = 1.0f / rayleigh_raw[2];
    const float absorption_inv = 1.0f / absorption_raw[1];
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SKY_ATMOSPHERE_VERSION;
    out->enabled = 1;
    out->flags = AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN;
    out->placement = AGES_SKY_PLANET_TOP_AT_ORIGIN;
    out->ground_radius_km = 6360.0f;
    out->atmosphere_height_km = 6420.0f - 6360.0f;
    out->multi_scattering_factor = 1.0f;
    out->trace_sample_count_scale = 1.0f;
    out->ground_albedo = rgb(0.40197778f, 0.40197778f, 0.40197778f); /* FColor(170) in linear */
    out->rayleigh_scattering =
        rgb(rayleigh_raw[0] * rayleigh_inv, rayleigh_raw[1] * rayleigh_inv, rayleigh_raw[2] * rayleigh_inv);
    out->rayleigh_scattering_scale_per_km = rayleigh_raw[2];
    out->rayleigh_exponential_distribution_km = 8.0f;
    out->mie_scattering = rgb(1.0f, 1.0f, 1.0f);
    out->mie_scattering_scale_per_km = 0.003996f;
    out->mie_absorption = rgb(1.0f, 1.0f, 1.0f);
    out->mie_absorption_scale_per_km = 0.000444f;
    out->mie_anisotropy = 0.8f;
    out->mie_exponential_distribution_km = 1.2f;
    out->absorption =
        rgb(absorption_raw[0] * absorption_inv, absorption_raw[1] * absorption_inv, absorption_raw[2] * absorption_inv);
    out->absorption_scale_per_km = absorption_raw[1];
    out->absorption_tip_altitude_km = 25.0f;
    out->absorption_tip_value = 1.0f;
    out->absorption_width_km = 15.0f;
    out->sky_luminance_factor = rgb(1.0f, 1.0f, 1.0f);
    out->sky_and_ap_luminance_factor = rgb(1.0f, 1.0f, 1.0f);
    out->aerial_perspective_view_distance_scale = 1.0f;
    out->height_fog_contribution = 1.0f;
    out->transmittance_min_light_elevation_rad = -90.0f * (AGES_SKY_PI / 180.0f);
    out->aerial_perspective_start_depth_km = 0.1f;
}

static void clamp_rgb(ages_sky_rgb* c, float lo, float hi)
{
    c->r = ages_sky_epic_clampf(c->r, lo, hi);
    c->g = ages_sky_epic_clampf(c->g, lo, hi);
    c->b = ages_sky_epic_clampf(c->b, lo, hi);
}

void ages_sky_epic_clamp_atmosphere(ages_sky_atmosphere* a)
{
    a->enabled = a->enabled != 0;
    a->flags &= AGES_SKY_ATMOSPHERE_HOLDOUT | AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN;
    if (a->placement < AGES_SKY_PLANET_TOP_AT_ORIGIN || a->placement > AGES_SKY_PLANET_CENTER_AT_POSITION)
        a->placement = AGES_SKY_PLANET_TOP_AT_ORIGIN;
    a->ground_radius_km = ages_sky_epic_clampf(a->ground_radius_km, 0.1f, 10000.0f);
    a->atmosphere_height_km = ages_sky_epic_clampf(a->atmosphere_height_km, 0.1f, 10000.0f);
    a->multi_scattering_factor = ages_sky_epic_clampf(a->multi_scattering_factor, 0.0f, 100.0f);
    a->trace_sample_count_scale = ages_sky_epic_clampf(a->trace_sample_count_scale, 0.25f, 1000.0f);
    clamp_rgb(&a->ground_albedo, 0.0f, 1.0f);
    clamp_rgb(&a->rayleigh_scattering, 0.0f, 1e6f);
    a->rayleigh_scattering_scale_per_km = ages_sky_epic_clampf(a->rayleigh_scattering_scale_per_km, 0.0f, 1e6f);
    a->rayleigh_exponential_distribution_km = ages_sky_epic_clampf(a->rayleigh_exponential_distribution_km, 0.001f, 1e6f);
    clamp_rgb(&a->mie_scattering, 0.0f, 1e6f);
    a->mie_scattering_scale_per_km = ages_sky_epic_clampf(a->mie_scattering_scale_per_km, 0.0f, 1e6f);
    clamp_rgb(&a->mie_absorption, 0.0f, 1e6f);
    a->mie_absorption_scale_per_km = ages_sky_epic_clampf(a->mie_absorption_scale_per_km, 0.0f, 1e6f);
    a->mie_anisotropy = ages_sky_epic_clampf(a->mie_anisotropy, 0.0f, 0.999f);
    a->mie_exponential_distribution_km = ages_sky_epic_clampf(a->mie_exponential_distribution_km, 0.001f, 1e6f);
    clamp_rgb(&a->absorption, 0.0f, 1e6f);
    a->absorption_scale_per_km = ages_sky_epic_clampf(a->absorption_scale_per_km, 0.0f, 1e6f);
    a->absorption_tip_altitude_km = ages_sky_epic_clampf(a->absorption_tip_altitude_km, 0.0f, 1e6f);
    a->absorption_tip_value = ages_sky_epic_clampf(a->absorption_tip_value, 0.0f, 1e6f);
    a->absorption_width_km = ages_sky_epic_clampf(a->absorption_width_km, 0.0f, 1e6f);
    clamp_rgb(&a->sky_luminance_factor, 0.0f, 1e9f);
    clamp_rgb(&a->sky_and_ap_luminance_factor, 0.0f, 1e9f);
    a->aerial_perspective_view_distance_scale = ages_sky_epic_clampf(a->aerial_perspective_view_distance_scale, 0.0f, 1e6f);
    a->height_fog_contribution = ages_sky_epic_clampf(a->height_fog_contribution, 0.0f, 1e6f);
    a->transmittance_min_light_elevation_rad =
        ages_sky_epic_clampf(a->transmittance_min_light_elevation_rad, -AGES_SKY_PI * 0.5f, AGES_SKY_PI * 0.5f);
    a->aerial_perspective_start_depth_km = ages_sky_epic_clampf(a->aerial_perspective_start_depth_km, 0.001f, 1e6f);
}

float ages_sky_epic_ap_start_depth_km(float start_depth_km, float near_plane, float meters_per_unit)
{
    const float start = start_depth_km < 0.0f ? 0.0f : start_depth_km;
    const float near_km = near_plane * (meters_per_unit / 1000.0f);
    return start > near_km ? start : near_km;
}

/* ---- exponential height fog component ----------------------------------------- */

void ages_sky_epic_default_height_fog(ages_sky_height_fog* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SKY_HEIGHT_FOG_VERSION;
    out->enabled = 1;
    out->flags = AGES_SKY_FOG_RENDER_IN_MAIN | AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS | AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE;
    out->density_per_m = 0.002f;            /* FogDensity 0.02 */
    out->height_falloff_per_m = 0.02f;      /* FogHeightFalloff 0.2 */
    out->second_density_per_m = 0.0f;
    out->second_height_falloff_per_m = 0.02f;
    out->second_height_offset_m = 0.0f;
    out->inscattering_luminance = rgb(0.0f, 0.0f, 0.0f);
    out->max_opacity = 1.0f;
    out->directional_inscattering_luminance = rgb(0.0f, 0.0f, 0.0f);
    out->directional_inscattering_exponent = 4.0f;
    out->directional_inscattering_start_distance_m = 100.0f;  /* 10000 cm */
    out->start_distance_m = 0.0f;
    out->end_distance_m = 0.0f;
    out->cutoff_distance_m = 0.0f;
    out->sky_atmosphere_ambient_contribution_color_scale = rgb(1.0f, 1.0f, 1.0f);
    out->inscattering_texture_angle_rad = 0.0f;
    out->inscattering_texture_tint = rgb(1.0f, 1.0f, 1.0f);
    out->fully_directional_inscattering_distance_m = 1000.0f; /* 100000 cm */
    out->non_directional_inscattering_distance_m = 10.0f;     /* 1000 cm */
    out->inscattering_texture_mip_count = 1.0f;
    out->sky_light_affects_fog_strength = 0.0f;
    out->sky_light_affects_fog_roughness = 0.15f;
    out->volumetric_scattering_distribution = 0.2f;
    out->volumetric_albedo = rgb(1.0f, 1.0f, 1.0f);
    out->volumetric_emissive = rgb(0.0f, 0.0f, 0.0f);
    out->volumetric_extinction_scale = 1.0f;
    out->volumetric_distance_m = 60.0f;                       /* 6000 cm */
    out->volumetric_start_distance_m = 0.0f;
    out->volumetric_near_fade_in_distance_m = 0.0f;
    out->volumetric_static_lighting_scattering_intensity = 1.0f;
}

void ages_sky_epic_clamp_height_fog(ages_sky_height_fog* f)
{
    f->enabled = f->enabled != 0;
    f->flags &= 0xFFu;
    /* UE clamps the UI density to 0..10 and falloff to 0..2 (stored /1000 per cm). */
    f->density_per_m = ages_sky_epic_clampf(f->density_per_m, 0.0f, 1.0f);
    f->height_falloff_per_m = ages_sky_epic_clampf(f->height_falloff_per_m, 0.0f, 0.2f);
    f->second_density_per_m = ages_sky_epic_clampf(f->second_density_per_m, 0.0f, 1.0f);
    f->second_height_falloff_per_m = ages_sky_epic_clampf(f->second_height_falloff_per_m, 0.0f, 0.2f);
    f->second_height_offset_m = ages_sky_epic_clampf(f->second_height_offset_m, -1e9f, 1e9f);
    clamp_rgb(&f->inscattering_luminance, 0.0f, 1e9f);
    f->max_opacity = ages_sky_epic_clampf(f->max_opacity, 0.0f, 1.0f);
    clamp_rgb(&f->directional_inscattering_luminance, 0.0f, 1e9f);
    f->directional_inscattering_exponent = ages_sky_epic_clampf(f->directional_inscattering_exponent, 0.0f, 1e6f);
    f->directional_inscattering_start_distance_m =
        ages_sky_epic_clampf(f->directional_inscattering_start_distance_m, 0.0f, 1e9f);
    f->start_distance_m = ages_sky_epic_clampf(f->start_distance_m, 0.0f, 1e9f);
    f->end_distance_m = ages_sky_epic_clampf(f->end_distance_m, 0.0f, 1e10f);
    f->cutoff_distance_m = ages_sky_epic_clampf(f->cutoff_distance_m, 0.0f, 1e10f);
    clamp_rgb(&f->sky_atmosphere_ambient_contribution_color_scale, 0.0f, 1e9f);
    f->inscattering_texture_angle_rad = ages_sky_epic_clampf(f->inscattering_texture_angle_rad, 0.0f, 2.0f * AGES_SKY_PI);
    clamp_rgb(&f->inscattering_texture_tint, 0.0f, 1e9f);
    f->fully_directional_inscattering_distance_m =
        ages_sky_epic_clampf(f->fully_directional_inscattering_distance_m, 0.0f, 1e9f);
    f->non_directional_inscattering_distance_m = ages_sky_epic_clampf(f->non_directional_inscattering_distance_m, 0.0f,
                                                                      f->fully_directional_inscattering_distance_m);
    f->inscattering_texture_mip_count = ages_sky_epic_clampf(f->inscattering_texture_mip_count, 1.0f, 32.0f);
    f->sky_light_affects_fog_strength = ages_sky_epic_clampf(f->sky_light_affects_fog_strength, 0.0f, 1.0f);
    f->sky_light_affects_fog_roughness = ages_sky_epic_clampf(f->sky_light_affects_fog_roughness, 0.0f, 1.0f);
    f->volumetric_scattering_distribution = ages_sky_epic_clampf(f->volumetric_scattering_distribution, -0.99f, 0.99f);
    clamp_rgb(&f->volumetric_albedo, 0.0f, 1.0f);
    clamp_rgb(&f->volumetric_emissive, 0.0f, 1e9f);
    f->volumetric_extinction_scale = ages_sky_epic_clampf(f->volumetric_extinction_scale, 0.0f, 1e6f);
    f->volumetric_distance_m = ages_sky_epic_clampf(f->volumetric_distance_m, 0.0f, 1e9f);
    f->volumetric_start_distance_m = ages_sky_epic_clampf(f->volumetric_start_distance_m, 0.0f, 1e9f);
    f->volumetric_near_fade_in_distance_m = ages_sky_epic_clampf(f->volumetric_near_fade_in_distance_m, 0.0f, 1e9f);
    f->volumetric_static_lighting_scattering_intensity =
        ages_sky_epic_clampf(f->volumetric_static_lighting_scattering_intensity, 0.0f, 1e6f);
}

/* ---- volumetric cloud component ------------------------------------------------ */

void ages_sky_epic_default_clouds(ages_sky_clouds* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SKY_CLOUDS_VERSION;
    out->enabled = 1;
    out->flags = AGES_SKY_CLOUDS_RENDER_IN_MAIN | AGES_SKY_CLOUDS_VISIBLE_IN_SKY_CAPTURE;
    out->layer_bottom_altitude_km = 5.0f;
    out->layer_height_km = 10.0f;
    out->tracing_start_max_distance_km = 350.0f;
    out->tracing_start_distance_from_camera_km = 0.0f;
    out->tracing_max_distance_mode = AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY;
    out->tracing_max_distance_km = 50.0f;
    out->planet_radius_km = 6360.0f;
    out->ground_albedo = rgb(0.40197778f, 0.40197778f, 0.40197778f);
    out->sky_light_cloud_bottom_occlusion = 0.5f;
    out->view_sample_count_scale = 1.0f;
    out->reflection_view_sample_count_scale = 1.0f;
    out->shadow_view_sample_count_scale = 1.0f;
    out->shadow_reflection_view_sample_count_scale = 1.0f;
    out->shadow_tracing_distance_km = 15.0f;
    out->stop_tracing_transmittance_threshold = 0.005f;
}

void ages_sky_epic_clamp_clouds(ages_sky_clouds* c)
{
    c->enabled = c->enabled != 0;
    c->flags &= 0xFu;
    c->layer_bottom_altitude_km = ages_sky_epic_clampf(c->layer_bottom_altitude_km, 0.0f, 10000.0f);
    c->layer_height_km = ages_sky_epic_clampf(c->layer_height_km, 0.1f, 10000.0f);
    c->tracing_start_max_distance_km = ages_sky_epic_clampf(c->tracing_start_max_distance_km, 1.0f, 1e6f);
    c->tracing_start_distance_from_camera_km = ages_sky_epic_clampf(c->tracing_start_distance_from_camera_km, 0.0f, 1e6f);
    if (c->tracing_max_distance_mode != AGES_SKY_CLOUD_MAX_FROM_CAMERA)
        c->tracing_max_distance_mode = AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY;
    c->tracing_max_distance_km = ages_sky_epic_clampf(c->tracing_max_distance_km, 0.1f, 1e6f);
    c->planet_radius_km = ages_sky_epic_clampf(c->planet_radius_km, 0.1f, 10000.0f);
    clamp_rgb(&c->ground_albedo, 0.0f, 1.0f);
    c->sky_light_cloud_bottom_occlusion = ages_sky_epic_clampf(c->sky_light_cloud_bottom_occlusion, 0.0f, 1.0f);
    c->view_sample_count_scale = ages_sky_epic_clampf(c->view_sample_count_scale, 0.05f, 1000.0f);
    c->reflection_view_sample_count_scale = ages_sky_epic_clampf(c->reflection_view_sample_count_scale, 0.05f, 1000.0f);
    c->shadow_view_sample_count_scale = ages_sky_epic_clampf(c->shadow_view_sample_count_scale, 0.05f, 1000.0f);
    c->shadow_reflection_view_sample_count_scale =
        ages_sky_epic_clampf(c->shadow_reflection_view_sample_count_scale, 0.05f, 1000.0f);
    c->shadow_tracing_distance_km = ages_sky_epic_clampf(c->shadow_tracing_distance_km, 0.1f, 1e6f);
    c->stop_tracing_transmittance_threshold = ages_sky_epic_clampf(c->stop_tracing_transmittance_threshold, 0.0f, 1.0f);
    c->ap_rayleigh_start_distance_km = ages_sky_epic_clampf(c->ap_rayleigh_start_distance_km, 0.0f, 1e6f);
    c->ap_rayleigh_fade_distance_km = ages_sky_epic_clampf(c->ap_rayleigh_fade_distance_km, 0.0f, 1e6f);
    c->ap_mie_start_distance_km = ages_sky_epic_clampf(c->ap_mie_start_distance_km, 0.0f, 1e6f);
    c->ap_mie_fade_distance_km = ages_sky_epic_clampf(c->ap_mie_fade_distance_km, 0.0f, 1e6f);
}

/* ---- directional light used as an atmosphere light ----------------------------- */

void ages_sky_epic_default_light(ages_sky_light* out)
{
    memset(out, 0, sizeof(*out));
    out->illuminance_lux = 10.0f;                                  /* Intensity */
    out->color = rgb(1.0f, 1.0f, 1.0f);
    out->disc_half_apex_angle_rad = 0.5f * 0.5357f * (AGES_SKY_PI / 180.0f); /* LightSourceAngle / 2 */
    out->disc_color_scale = rgb(1.0f, 1.0f, 1.0f);
    out->cloud_shadow_strength = 1.0f;
    out->cloud_shadow_on_atmosphere_strength = 1.0f;
    out->cloud_shadow_on_surface_strength = 1.0f;
    out->cloud_shadow_extent_km = 150.0f;
    out->cloud_shadow_map_resolution_scale = 1.0f;
    out->cloud_shadow_ray_sample_count_scale = 1.0f;
    out->cloud_shadow_depth_bias = 0.0f;
    out->cloud_scattered_luminance_scale = rgb(1.0f, 1.0f, 1.0f);
    /* bCastCloudShadows, bCastShadowsOnClouds and per-pixel transmittance are off.
     * Atmosphere light 0 also drives height-fog directional inscattering. */
    out->flags = AGES_SKY_LIGHT_ENABLED | AGES_SKY_LIGHT_FOG_SUN;
}

void ages_sky_epic_clamp_light(ages_sky_light* l)
{
    l->flags &= 0x1Fu;
    l->illuminance_lux = ages_sky_epic_clampf(l->illuminance_lux, 0.0f, 1e9f);
    clamp_rgb(&l->color, 0.0f, 1e6f);
    /* A zero disc would give an infinite luminance. */
    l->disc_half_apex_angle_rad = ages_sky_epic_clampf(l->disc_half_apex_angle_rad, 1e-4f, AGES_SKY_PI * 0.5f);
    clamp_rgb(&l->disc_color_scale, 0.0f, 1e9f);
    l->cloud_shadow_strength = ages_sky_epic_clampf(l->cloud_shadow_strength, 0.0f, 1e3f);
    l->cloud_shadow_on_atmosphere_strength = ages_sky_epic_clampf(l->cloud_shadow_on_atmosphere_strength, 0.0f, 1e3f);
    l->cloud_shadow_on_surface_strength = ages_sky_epic_clampf(l->cloud_shadow_on_surface_strength, 0.0f, 1e3f);
    l->cloud_shadow_extent_km = ages_sky_epic_clampf(l->cloud_shadow_extent_km, 1.0f, 1e5f);
    l->cloud_shadow_map_resolution_scale = ages_sky_epic_clampf(l->cloud_shadow_map_resolution_scale, 0.25f, 8.0f);
    l->cloud_shadow_ray_sample_count_scale = ages_sky_epic_clampf(l->cloud_shadow_ray_sample_count_scale, 0.25f, 8.0f);
    l->cloud_shadow_depth_bias = ages_sky_epic_clampf(l->cloud_shadow_depth_bias, -1e3f, 1e3f);
    clamp_rgb(&l->cloud_scattered_luminance_scale, 0.0f, 1e9f);
}

/* ---- local fog volume component ------------------------------------------------ */

void ages_sky_epic_default_fog_volume(ages_sky_fog_volume_desc* out)
{
    memset(out, 0, sizeof(*out));
    out->radial_density = 1.0f;
    out->height_density = 1.0f;
    out->height_falloff = 1000.0f;
    out->height_offset = 0.0f;
    out->phase_g = 0.2f;
    out->albedo = rgb(1.0f, 1.0f, 1.0f);
    out->emissive = rgb(0.0f, 0.0f, 0.0f);
    out->start_distance_m = 0.0f;
    out->sort_priority = 0;
    out->enabled = 1;
}

void ages_sky_epic_clamp_fog_volume(ages_sky_fog_volume_desc* d)
{
    d->radial_density = ages_sky_epic_clampf(d->radial_density, 0.0f, 2.0f);
    d->height_density = ages_sky_epic_clampf(d->height_density, 0.0f, 2.0f);
    d->height_falloff = ages_sky_epic_clampf(d->height_falloff, 1.0f, 5000.0f);
    d->height_offset = ages_sky_epic_clampf(d->height_offset, -2.0f, 2.0f);
    d->phase_g = ages_sky_epic_clampf(d->phase_g, 0.0f, 0.999f);
    clamp_rgb(&d->albedo, 0.0f, 1.0f);
    clamp_rgb(&d->emissive, 0.0f, 1e9f);
    d->start_distance_m = ages_sky_epic_clampf(d->start_distance_m, 0.0f, 1e9f);
    d->sort_priority = d->sort_priority < -127 ? -127 : (d->sort_priority > 127 ? 127 : d->sort_priority);
    d->enabled = d->enabled != 0;
}
