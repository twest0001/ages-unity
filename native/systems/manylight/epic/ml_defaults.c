// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/MegaLights/{MegaLights.cpp,MegaLightsSampling.cpp,
//           MegaLightsResolve.cpp,MegaLightsDenoising.cpp,MegaLightsRayTracing.cpp},
//           Engine/Source/Runtime/Renderer/Private/LightGridInjection.cpp (variable defaults only)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_manylight_epic.h"

void ages_manylight_epic_quality_defaults(ages_manylight_quality* q)
{
    q->downsample_mode = 2;
    q->samples_per_pixel = 4;
    q->features = AGES_MANYLIGHT_FEATURE_GUIDE_BY_HISTORY | AGES_MANYLIGHT_FEATURE_TEMPORAL |
                  AGES_MANYLIGHT_FEATURE_SPATIAL | AGES_MANYLIGHT_FEATURE_SCREEN_TRACES |
                  AGES_MANYLIGHT_FEATURE_HARDWARE_RAYS | AGES_MANYLIGHT_FEATURE_SOFT_SHADOWS;
    q->max_lights_per_cell = 32;
    q->grid_pixel_size = 64;
    q->grid_slices = 32;
    q->min_sample_weight = 0.001f;
    q->max_shading_weight = 20.0f;
    q->max_shading_weight_hidden = 5.0f;
    q->hidden_pdf_weight = 0.1f;
    q->hidden_pdf_weight_history_miss = 0.4f;
    q->temporal_min_frames_history_miss = 4;
    q->temporal_max_frames = 12;
    q->neighborhood_clamp_scale = 1.0f;
    q->history_distance_threshold = 0.03f;
    q->spatial_depth_weight_scale = 10000.0f;
    q->spatial_kernel_radius = 8.0f;
    q->spatial_num_samples = 4;
    q->spatial_max_disocclusion_frames = 2;
    q->spatial_disocclusion_diffuse_scale = 2.0f;
    q->spatial_disocclusion_specular_scale = 1.0f;
    q->spatial_history_stddev_threshold = 0.15f;
    q->screen_trace_max_iterations = 50;
    /* The source distances are in its world units (centimetres): 100 and 0.05. */
    q->screen_trace_max_distance_m = 1.0f;
    q->screen_trace_depth_thickness = 0.005f;
    q->screen_trace_depth_thickness_no_fallback = 0.01f;
    q->screen_trace_normal_bias_m = 0.0005f;
    q->grid_max_distance_m = 0.0f;
    q->_pad0 = 0;
    q->_pad1 = 0;
}

static float clamp_f(float v, float lo, float hi, float fallback)
{
    if (v != v) return fallback; /* NaN */
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t clamp_u(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void ages_manylight_epic_quality_clamp(ages_manylight_quality* q)
{
    ages_manylight_quality d = *q;
    ages_manylight_epic_quality_defaults(&d);
#define F(name, lo, hi) q->name = clamp_f(q->name, lo, hi, d.name)
    q->downsample_mode = clamp_u(q->downsample_mode, 0, 2);
    q->samples_per_pixel = q->samples_per_pixel >= 4 ? 4u : (q->samples_per_pixel >= 2 ? 2u : 1u);
    q->features &= 0x3Fu;
    q->max_lights_per_cell = clamp_u(q->max_lights_per_cell, 1, AGES_MANYLIGHT_MAX_LIGHTS_PER_CELL);
    q->grid_pixel_size = clamp_u(q->grid_pixel_size, 8, 256);
    q->grid_slices = clamp_u(q->grid_slices, 1, 64);
    F(min_sample_weight, 1e-6f, 10.0f);
    F(max_shading_weight, 1.0f, 65000.0f);
    F(max_shading_weight_hidden, 1.0f, 65000.0f);
    F(hidden_pdf_weight, 0.001f, 1.0f);
    F(hidden_pdf_weight_history_miss, 0.001f, 1.0f);
    q->temporal_min_frames_history_miss = clamp_u(q->temporal_min_frames_history_miss, 1, 31);
    q->temporal_max_frames = clamp_u(q->temporal_max_frames, 1, 31);
    F(neighborhood_clamp_scale, 0.0f, 100.0f);
    F(history_distance_threshold, 0.0f, 1.0f);
    F(spatial_depth_weight_scale, 0.0f, 1e7f);
    F(spatial_kernel_radius, 0.0f, 64.0f);
    q->spatial_num_samples = clamp_u(q->spatial_num_samples, 0, 32);
    q->spatial_max_disocclusion_frames = clamp_u(q->spatial_max_disocclusion_frames, 0, 31);
    F(spatial_disocclusion_diffuse_scale, 0.0f, 100.0f);
    F(spatial_disocclusion_specular_scale, 0.0f, 100.0f);
    F(spatial_history_stddev_threshold, 0.0f, 100.0f);
    q->screen_trace_max_iterations = clamp_u(q->screen_trace_max_iterations, 1, 512);
    F(screen_trace_max_distance_m, 0.0f, 1000.0f);
    F(screen_trace_depth_thickness, 0.0f, 1.0f);
    F(screen_trace_depth_thickness_no_fallback, 0.0f, 1.0f);
    F(screen_trace_normal_bias_m, 0.0f, 10.0f);
    F(grid_max_distance_m, 0.0f, 1e7f);
#undef F
    q->_pad0 = 0;
    q->_pad1 = 0;
}
