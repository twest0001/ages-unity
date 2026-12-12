// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/FogRendering.cpp (InitFogConstants, SetupFogUniformParameters);
//           Engine/Source/Runtime/Renderer/Private/SceneCore.cpp (FExponentialHeightFogSceneInfo);
//           Engine/Source/Runtime/Renderer/Private/VolumetricFog.cpp (VolumetricFogTemporalRandom,
//             GetVolumetricFogGridZParams, SetupVolumetricFogGlobalData, SetupVolumetricFogIntegrationParameters);
//           Engine/Source/Runtime/Renderer/Private/Froxel/FroxelGridUtils.cpp;
//           Engine/Source/Runtime/RenderCore/Public/RenderUtils.h (CalculateGridZParams);
//           Engine/Source/Runtime/Core/Public/Math/Halton.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes from the original: plain C writing our constant blocks; parameters
 * are per metre and converted to host units; heights are measured along the
 * host's up axis; no orthographic height adjustment, simple-fog or reduced
 * shader-set paths; one directional light (index 0); luminance weights are the
 * Rec.709 working space only; the grid Z exponent is bounded so absurd
 * settings cannot produce infinities. */
#include <float.h>
#include <math.h>
#include <string.h>

#include "ages/epic/ages_sky_epic.h"
#include "sky_epic_private.h"

/* UE's 65536 cm observer height range above the fog height, in metres. */
#define AGES_SKY_FOG_MAX_OBSERVER_METRES 655.36
/* UE GMaxVolumeTextureDimensions. */
#define AGES_SKY_FOG_MAX_GRID 2048u

static float finite_clamp(double v)
{
    if (v > FLT_MAX) return FLT_MAX;
    if (v < -FLT_MAX) return -FLT_MAX;
    return (float)v;
}

static double height_along_up(const ages_space* space, double x, double y, double z)
{
    return x * space->up.x + y * space->up.y + z * space->up.z; /* AGES-AXIS-OK: dot with space->up */
}

void ages_sky_epic_height_fog_gpu(const ages_sky_height_fog* f, const ages_space* space, const double camera_position[3],
                                  const ages_sky_gpu_lights* lights, ages_sky_gpu_height_fog* out)
{
    memset(out, 0, sizeof(*out));
    const double mpu = space->meters_per_unit;
    const double units = 1.0 / mpu; /* host units per metre */
    const int match = (f->flags & AGES_SKY_FOG_MATCH_VOLUMETRIC) != 0;
    const int cubemap = (f->flags & AGES_SKY_FOG_INSCATTERING_TEXTURE) != 0;

    const double fog_height = height_along_up(space, f->origin.x, f->origin.y, f->origin.z); /* AGES-AXIS-OK: vec3 */
    const double density[2] = {f->density_per_m * mpu, f->second_density_per_m * mpu};
    const double falloff[2] = {f->height_falloff_per_m * mpu, f->second_height_falloff_per_m * mpu};
    const double height[2] = {fog_height, fog_height + f->second_height_offset_m * units};

    /* Only layers with density limit the observer height. */
    double max_observer = FLT_MAX;
    for (int i = 0; i < 2; ++i) {
        const double limit = height[i] + AGES_SKY_FOG_MAX_OBSERVER_METRES * units;
        if (density[i] > 0.0 && limit < max_observer) max_observer = limit;
    }
    double observer = height_along_up(space, camera_position[0], camera_position[1], camera_position[2]);
    if (observer > max_observer) observer = max_observer;

    float collapsed[2];
    for (int i = 0; i < 2; ++i) {
        double power = -falloff[i] * (observer - height[i]);
        if (!(power > -125.0)) power = -125.0; /* IEEE float exponent range */
        if (power > 126.0) power = 126.0;
        collapsed[i] = finite_clamp(density[i] * pow(2.0, power));
    }

    out->params = ages_sky_epic_f4(collapsed[0], (float)falloff[0], finite_clamp(max_observer),
                                   finite_clamp(f->start_distance_m * units));
    out->params2 = ages_sky_epic_f4(collapsed[1], (float)falloff[1], (float)density[1], finite_clamp(height[1]));
    out->params3 = ages_sky_epic_f4((float)density[0], finite_clamp(height[0]), cubemap ? 1.0f : 0.0f,
                                    finite_clamp(f->cutoff_distance_m * units));

    const ages_sky_rgb color = match ? f->volumetric_emissive
                                     : (cubemap ? f->inscattering_texture_tint : f->inscattering_luminance);
    out->color = ages_sky_epic_f4(color.r, color.g, color.b, 1.0f - f->max_opacity);

    /* Directional inscattering towards the first light. */
    const int sun = lights->illuminance_outer_space[0].w > 0.0f;
    float start = -1.0f;
    float exponent = match ? 1.0f : f->directional_inscattering_exponent;
    if (sun) {
        start = match ? 0.0f : finite_clamp(f->directional_inscattering_start_distance_m * units);
        out->directional_light = lights->direction[0];
        if (!match) {
            const float luminance = lights->illuminance_outer_space[0].x * 0.2126f +
                                    lights->illuminance_outer_space[0].y * 0.7152f +
                                    lights->illuminance_outer_space[0].z * 0.0722f; /* AGES-AXIS-OK: blue weight */
            out->directional_color.x = f->directional_inscattering_luminance.r * luminance;
            out->directional_color.y = f->directional_inscattering_luminance.g * luminance;
            out->directional_color.z = f->directional_inscattering_luminance.b * luminance; /* AGES-AXIS-OK: blue */
        }
    }
    out->directional_light.w = start;
    out->directional_color.w = ages_sky_epic_clampf(exponent, 0.000001f, 1000.0f);

    const double fully = f->fully_directional_inscattering_distance_m * units;
    const double non = f->non_directional_inscattering_distance_m * units;
    const double range = fully - non;
    const double min_range = 1e-7 / mpu; /* 0.00001 cm */
    const double inv_range = 1.0 / (range > min_range ? range : min_range);
    out->inscattering_texture =
        ages_sky_epic_f4(finite_clamp(inv_range), finite_clamp(-non * inv_range),
                         cubemap ? f->inscattering_texture_mip_count : 1.0f, finite_clamp(f->end_distance_m * units));

    out->cubemap_rotation =
        ages_sky_epic_f4(sinf(f->inscattering_texture_angle_rad), cosf(f->inscattering_texture_angle_rad),
                         f->sky_light_affects_fog_strength, f->sky_light_affects_fog_roughness);
    out->sky_ambient_scale = ages_sky_epic_f4(f->sky_atmosphere_ambient_contribution_color_scale.r,
                                              f->sky_atmosphere_ambient_contribution_color_scale.g,
                                              f->sky_atmosphere_ambient_contribution_color_scale.b, 1.0f);

    const double near_fade = f->volumetric_near_fade_in_distance_m * units;
    out->volumetric = ages_sky_epic_f4(finite_clamp(f->volumetric_start_distance_m * units),
                                       near_fade > 0.0 ? finite_clamp(1.0 / near_fade) : 100000000.0f, /* AGES-AXIS-OK: step */
                                       ages_sky_epic_clampf(f->volumetric_scattering_distribution, -0.99f, 0.99f), 0.0f);
    if (match) {
        out->volumetric_albedo.x = f->volumetric_albedo.r;
        out->volumetric_albedo.y = f->volumetric_albedo.g;
        out->volumetric_albedo.z = f->volumetric_albedo.b; /* AGES-AXIS-OK: blue */
    }
    out->volumetric_albedo.w =
        finite_clamp((f->volumetric_start_distance_m + (double)f->volumetric_distance_m) * units);
}

static uint32_t grid_pixel_size(uint32_t width, uint32_t height, const ages_sky_quality* q)
{
    uint32_t pixel = q->fog_grid_pixel_size ? q->fog_grid_pixel_size : 1u;
    /* Only for extreme resolutions: keep the froxel texture addressable. */
    if ((width + pixel - 1u) / pixel > AGES_SKY_FOG_MAX_GRID || (height + pixel - 1u) / pixel > AGES_SKY_FOG_MAX_GRID) {
        const uint32_t x = (width + AGES_SKY_FOG_MAX_GRID - 1u) / AGES_SKY_FOG_MAX_GRID;
        const uint32_t y = (height + AGES_SKY_FOG_MAX_GRID - 1u) / AGES_SKY_FOG_MAX_GRID;
        pixel = x > y ? x : y;
    }
    return pixel;
}

void ages_sky_epic_fog_grid_size(uint32_t width, uint32_t height, const ages_sky_quality* q, uint32_t out_xyz[3])
{
    const uint32_t pixel = grid_pixel_size(width, height, q);
    out_xyz[0] = (width + pixel - 1u) / pixel;
    out_xyz[1] = (height + pixel - 1u) / pixel;
    out_xyz[2] = q->fog_grid_size_z ? q->fog_grid_size_z : 1u;
}

void ages_sky_epic_fog_grid_z_params(float near_plane, float far_plane, float depth_distribution_scale,
                                     uint32_t grid_size_z, float out_bos[3])
{
    /* Depths in centimetres, as the original: slice = log2(z*B + O) * S. */
    const double near_offset = 0.095 * 100.0;
    const double s = depth_distribution_scale > 0.01f ? depth_distribution_scale : 0.01;
    const double n = near_plane + near_offset;
    double f = far_plane;
    if (!(f > n + 1.0)) f = n + 1.0;
    double exponent = grid_size_z / s;
    if (exponent > 100.0) exponent = 100.0;
    const double o = (f - n * pow(2.0, exponent)) / (f - n);
    out_bos[0] = finite_clamp((1.0 - o) / n);
    out_bos[1] = finite_clamp(o);
    out_bos[2] = (float)s;
}

static float halton(uint32_t index, uint32_t base)
{
    float result = 0.0f;
    const float inv_base = 1.0f / (float)base;
    float fraction = inv_base;
    while (index > 0u) {
        result += (float)(index % base) * fraction;
        index /= base;
        fraction *= inv_base;
    }
    return result;
}

void ages_sky_epic_fog_jitter(uint32_t frame_index, uint32_t miss_count, ages_sky_f4 out_jitter[AGES_SKY_FOG_JITTER_COUNT])
{
    memset(out_jitter, 0, sizeof(*out_jitter) * AGES_SKY_FOG_JITTER_COUNT);
    const uint32_t count = ages_sky_epic_clampu(miss_count, 1u, AGES_SKY_FOG_JITTER_COUNT);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t frame = (frame_index - i) & 1023u;
        out_jitter[i] = ages_sky_epic_f4(halton(frame, 2u), halton(frame, 3u), halton(frame, 5u), 0.0f);
    }
}

static uint32_t miss_count(uint32_t v)
{
    if (v <= 1u) return 1u;
    if (v <= 4u) return 4u;
    if (v <= 8u) return 8u;
    return 16u;
}

void ages_sky_epic_volumetric_fog_gpu(const ages_sky_height_fog* f, const ages_sky_quality* q, const ages_space* space,
                                      const ages_sky_frame_input* in, uint32_t history_valid,
                                      ages_sky_gpu_volumetric_fog* out, ages_sky_resource_sizes* sizes)
{
    memset(out, 0, sizeof(*out));
    const double mpu = space->meters_per_unit;
    const int match = (f->flags & AGES_SKY_FOG_MATCH_VOLUMETRIC) != 0;
    const int temporal = (q->fog_flags & AGES_SKY_VFOG_TEMPORAL_REPROJECTION) != 0;

    uint32_t view[3], resource[3];
    ages_sky_epic_fog_grid_size(in->viewport_width, in->viewport_height, q, view);
    ages_sky_epic_fog_grid_size(in->buffer_width, in->buffer_height, q, resource);
    const uint32_t pixel = grid_pixel_size(in->buffer_width, in->buffer_height, q);
    /* Without reprojection every froxel counts as a history miss, so the count
     * is 1 there: the original only supersamples while reprojecting. */
    const uint32_t misses = temporal ? miss_count(q->fog_history_miss_supersample_count) : 1u;
    memcpy(sizes->fog_grid_view, view, sizeof(view));
    memcpy(sizes->fog_grid_resource, resource, sizeof(resource));

    out->view_grid.x = view[0];
    out->view_grid.y = view[1];
    out->view_grid.z = view[2]; /* AGES-AXIS-OK: froxel depth slice count */
    out->view_grid.w = pixel;
    out->resource_grid.x = resource[0];
    out->resource_grid.y = resource[1];
    out->resource_grid.z = resource[2]; /* AGES-AXIS-OK: froxel depth slice count */
    out->resource_grid.w = misses;

    /* The slice distribution is defined in centimetres; no resolution is spent
     * in front of the start distance. */
    const double units_to_cm = mpu * 100.0;
    double near_cm = in->near_plane * units_to_cm;
    const double start_cm = f->volumetric_start_distance_m * 100.0;
    if (start_cm > near_cm) near_cm = start_cm;
    const double far_cm = (f->volumetric_start_distance_m + (double)f->volumetric_distance_m) * 100.0;
    float bos[3];
    ages_sky_epic_fog_grid_z_params(finite_clamp(near_cm), finite_clamp(far_cm), q->fog_depth_distribution_scale,
                                    resource[2], bos);
    out->grid_z_params = ages_sky_epic_f4(finite_clamp(bos[0] * units_to_cm), bos[1], bos[2],
                                          finite_clamp(far_cm / units_to_cm));

    /* GetFroxelGridUVMaxForSampling: stop short of the froxels past the view. */
    const double span_x = (double)resource[0] * pixel;
    const double span_y = (double)resource[1] * pixel;
    const double covered_x = (double)((in->viewport_width + pixel - 1u) / pixel) * pixel - (pixel / 2u + 1u);
    const double covered_y = (double)((in->viewport_height + pixel - 1u) / pixel) * pixel - (pixel / 2u + 1u);
    out->sv_pos_to_volume_uv = ages_sky_epic_f4((float)(1.0 / span_x), (float)(1.0 / span_y),
                                                (float)(covered_x / span_x), (float)(covered_y / span_y));
    out->prev_uv_max =
        ages_sky_epic_f4(1.0f, 1.0f, history_valid ? ages_sky_epic_clampf(q->fog_history_weight, 0.0f, 1.0f) : 0.0f, 1.0f);

    if ((q->fog_flags & AGES_SKY_VFOG_JITTER) && temporal) {
        ages_sky_epic_fog_jitter(in->frame_index, misses, out->jitter);
    } else {
        for (uint32_t i = 0; i < misses; ++i) out->jitter[i] = ages_sky_epic_f4(0.5f, 0.5f, 0.5f, 0.0f);
    }

    const ages_sky_rgb color =
        match ? f->volumetric_emissive
              : ((f->flags & AGES_SKY_FOG_INSCATTERING_TEXTURE) ? f->inscattering_texture_tint : f->inscattering_luminance);
    out->inscattering = ages_sky_epic_f4(color.r, color.g, color.b, ages_sky_epic_clampf(q->fog_light_soft_fading, 0.0f, 1e6f));
    out->directional_inscattering.w = ages_sky_epic_clampf(f->volumetric_extinction_scale, 0.0f, 1e6f);

    /* The emissive property is per centimetre, scaled by 1/10000 unless the
     * height fog is made to match. */
    if (q->fog_flags & AGES_SKY_VFOG_EMISSIVE) {
        const double scale = (match ? 1.0 : 1.0 / 10000.0) * units_to_cm;
        out->emissive.x = finite_clamp(f->volumetric_emissive.r * scale);
        out->emissive.y = finite_clamp(f->volumetric_emissive.g * scale);
        out->emissive.z = finite_clamp(f->volumetric_emissive.b * scale); /* AGES-AXIS-OK: blue */
    }
    out->emissive.w = q->fog_inverse_squared_light_distance_bias_scale;
    out->albedo = ages_sky_epic_f4(f->volumetric_albedo.r, f->volumetric_albedo.g, f->volumetric_albedo.b,
                                   f->volumetric_static_lighting_scattering_intensity);
    out->depth_offset = ages_sky_epic_f4(
        q->fog_grid_center_offset_from_depth_buffer, q->fog_offset_threshold_to_accept_depth_buffer_offset,
        q->local_fog_max_density_into_volumetric_fog,
        (q->local_fog_flags & AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG) ? 1.0f : 0.0f);
}
