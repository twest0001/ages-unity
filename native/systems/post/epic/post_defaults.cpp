// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Scene.cpp (FPostProcessSettings constructor),
//           Engine/Source/Runtime/Engine/Classes/Engine/Scene.h (clamp ranges),
//           Engine/Source/Runtime/Engine/Private/SceneView.cpp (default-feature console variables)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Setting defaults and clamps of the post system. Distances are converted from
// cm to m. Exposure uses the extended luminance range (min/max in EV100).
// Bounds marked "ours" are not UE's: they only keep the maths finite.

#include "post/post_core.h"

#include <string.h>

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

constexpr float kBig = 1.0e6f; // ours

void clamp_exposure(ages_post_exposure_settings& e)
{
    if (e.method != AGES_POST_EXPOSURE_HISTOGRAM && e.method != AGES_POST_EXPOSURE_MANUAL)
        e.method = AGES_POST_EXPOSURE_HISTOGRAM;
    e.apply_physical_camera = e.apply_physical_camera != 0u ? 1u : 0u;
    e.bias_ev = clampf(e.bias_ev, -32.0f, 32.0f); // ours (UE: slider -15..15, no clamp)
    e.low_percent = clampf(e.low_percent, 0.0f, 100.0f);
    e.high_percent = clampf(e.high_percent, e.low_percent, 100.0f);
    e.min_ev100 = clampf(e.min_ev100, -10.0f, 32.0f); // upper bound ours
    e.max_ev100 = clampf(e.max_ev100, -10.0f, 32.0f);
    if (e.max_ev100 < e.min_ev100) e.max_ev100 = e.min_ev100; // ours
    e.speed_up = clampf(e.speed_up, 0.02f, kBig);
    e.speed_down = clampf(e.speed_down, 0.02f, kBig);
    e.histogram_min_ev100 = clampf(e.histogram_min_ev100, -32.0f, 31.0f); // ours
    e.histogram_max_ev100 = clampf(e.histogram_max_ev100, e.histogram_min_ev100 + 1.0f, 32.0f); // ours
    e.shutter_speed = clampf(e.shutter_speed, 0.01f, 8000.0f);
    e.iso = clampf(e.iso, 1.0f, kBig);
}

void clamp_local(ages_post_local_exposure_settings& l)
{
    // UE gives only slider ranges here; the bounds are ours.
    l.highlight_contrast = clampf(l.highlight_contrast, 0.0f, 4.0f);
    l.shadow_contrast = clampf(l.shadow_contrast, 0.0f, 4.0f);
    l.highlight_threshold = clampf(l.highlight_threshold, 0.0f, 32.0f);
    l.shadow_threshold = clampf(l.shadow_threshold, 0.0f, 32.0f);
    l.highlight_threshold_strength = clampf(l.highlight_threshold_strength, 0.0f, 1.0f);
    l.shadow_threshold_strength = clampf(l.shadow_threshold_strength, 0.0f, 1.0f);
    l.detail_strength = clampf(l.detail_strength, 0.0f, 4.0f);
    l.blurred_luminance_blend = clampf(l.blurred_luminance_blend, 0.0f, 1.0f);
    l.blurred_luminance_kernel_percent = clampf(l.blurred_luminance_kernel_percent, 0.0f, 100.0f);
    l.middle_grey_bias_ev = clampf(l.middle_grey_bias_ev, -32.0f, 32.0f);
}

void clamp_dof(ages_post_dof_settings& d)
{
    d.fstop = clampf(d.fstop, 1.0f, 32.0f);
    d.min_fstop = clampf(d.min_fstop, 0.0f, 32.0f);
    d.blade_count = clampi(d.blade_count, 4, 16);
    d.sensor_width_mm = clampf(d.sensor_width_mm, 0.1f, 1.0e4f); // upper bound ours
    d.squeeze_factor = clampf(d.squeeze_factor, 1.0f, 2.0f);
    d.focal_distance_m = clampf(d.focal_distance_m, 0.0f, kBig);
    d.depth_blur_km_for_50 = clampf(d.depth_blur_km_for_50, 0.000001f, 100.0f);
    d.depth_blur_radius_px = clampf(d.depth_blur_radius_px, 0.0f, 1.0e3f); // upper bound ours
    d.petzval_bokeh = clampf(d.petzval_bokeh, -10.0f, 10.0f);
    d.petzval_falloff = clampf(d.petzval_falloff, 0.0f, 1.0e3f);
    d.petzval_box_extent_x = clampf(d.petzval_box_extent_x, 0.0f, 1.0f);
    d.petzval_box_extent_y = clampf(d.petzval_box_extent_y, 0.0f, 1.0f);
    d.petzval_box_radius = clampf(d.petzval_box_radius, 0.0f, 1.0f);
    d.aspect_ratio_scalar = clampf(d.aspect_ratio_scalar, 0.0f, 100.0f);
    d.barrel_radius = clampf(d.barrel_radius, 0.0f, 1.0e4f);
    d.barrel_length = clampf(d.barrel_length, 0.0f, 1.0e4f);
}

void clamp_bloom(ages_post_bloom_settings& b)
{
    b.intensity = clampf(b.intensity, 0.0f, kBig);
    b.scatter_dispersion = clampf(b.scatter_dispersion, 0.0f, kBig);
    b.size = clampf(b.size, 0.0f, 4.0f);                     // upper bound ours
    b.center_u = clampf(b.center_u, 0.0f, 1.0f);             // ours
    b.center_v = clampf(b.center_v, 0.0f, 1.0f);             // ours
    b.prefilter_min = clampf(b.prefilter_min, -kBig, kBig);  // ours
    b.prefilter_max = clampf(b.prefilter_max, -kBig, kBig);  // ours
    b.prefilter_mult = clampf(b.prefilter_mult, 0.0f, kBig); // ours
    b.buffer_scale = clampf(b.buffer_scale, 0.0f, 1.0f);     // upper bound ours
    b.dirt_intensity = clampf(b.dirt_intensity, 0.0f, kBig);
    for (float& c : b.dirt_tint) c = clampf(c, 0.0f, kBig);
    if (b.kernel_width > 16384u) b.kernel_width = 16384u;    // ours
    if (b.kernel_height > 16384u) b.kernel_height = 16384u;  // ours
}

void clamp_flares(ages_post_flare_settings& f)
{
    // UE gives only slider ranges here; the bounds are ours.
    f.intensity = clampf(f.intensity, 0.0f, kBig);
    for (float& c : f.tint) c = clampf(c, 0.0f, kBig);
    f.bokeh_size_percent = clampf(f.bokeh_size_percent, 0.0f, 32.0f);
    f.threshold = clampf(f.threshold, 0.0f, kBig);
    for (float& c : f.ghost_tints) c = clampf(c, 0.0f, kBig);
}

template <typename T>
uint32_t clamp_block(T& block, void (*clamp)(T&), uint32_t feature)
{
    const T before = block;
    clamp(block);
    // The blocks have only 4-byte members, so there is no padding to compare.
    return memcmp(&before, &block, sizeof(T)) != 0 ? feature : 0u;
}

} // namespace

void post_core_default_settings(ages_post_settings* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_POST_SETTINGS_VERSION;
    out->features = 0u;

    ages_post_exposure_settings& e = out->exposure;
    e.method = AGES_POST_EXPOSURE_HISTOGRAM;
    e.apply_physical_camera = 1u;
    e.bias_ev = 1.0f; // r.DefaultFeature.AutoExposure.Bias
    e.low_percent = 10.0f;
    e.high_percent = 90.0f;
    e.min_ev100 = -10.0f;
    e.max_ev100 = 20.0f;
    e.speed_up = 3.0f;
    e.speed_down = 1.0f;
    e.histogram_min_ev100 = -10.0f;
    e.histogram_max_ev100 = 20.0f;
    e.shutter_speed = 60.0f;
    e.iso = 100.0f;

    ages_post_local_exposure_settings& l = out->local_exposure;
    l.highlight_contrast = 1.0f;
    l.shadow_contrast = 1.0f;
    // The two thresholds are not assigned in the constructor lines read: 0 is unverified.
    l.highlight_threshold = 0.0f;
    l.shadow_threshold = 0.0f;
    l.highlight_threshold_strength = 1.0f;
    l.shadow_threshold_strength = 1.0f;
    l.detail_strength = 1.0f;
    l.blurred_luminance_blend = 0.6f;
    l.blurred_luminance_kernel_percent = 50.0f;
    l.middle_grey_bias_ev = 0.0f;

    ages_post_dof_settings& d = out->depth_of_field;
    d.fstop = 4.0f;
    d.min_fstop = 1.2f;
    d.blade_count = 5;
    d.sensor_width_mm = 24.576f;
    d.squeeze_factor = 1.0f;
    d.focal_distance_m = 0.0f; // disabled until set
    d.depth_blur_km_for_50 = 1.0f;
    d.depth_blur_radius_px = 0.0f;
    d.petzval_bokeh = 0.0f;
    d.petzval_falloff = 1.0f;
    d.aspect_ratio_scalar = 1.0f;
    d.barrel_radius = 5.0f;
    d.barrel_length = 0.0f;

    ages_post_bloom_settings& b = out->bloom;
    b.intensity = 1.0f; // BloomConvolutionIntensity
    b.scatter_dispersion = 1.0f;
    b.size = 1.0f;
    b.center_u = 0.5f;
    b.center_v = 0.5f;
    b.prefilter_min = 7.0f;
    b.prefilter_max = 15000.0f;
    b.prefilter_mult = 15.0f;
    b.buffer_scale = 0.133f;
    b.dirt_intensity = 0.0f;
    b.dirt_tint[0] = b.dirt_tint[1] = b.dirt_tint[2] = 0.5f;

    ages_post_flare_settings& f = out->flares;
    f.intensity = 1.0f;
    f.tint[0] = f.tint[1] = f.tint[2] = 1.0f;
    f.bokeh_size_percent = 3.0f;
    f.threshold = 8.0f;
    static const float ghosts[AGES_POST_LENS_FLARE_COUNT * 4] = {
        1.0f, 0.8f, 0.4f, 0.6f,
        1.0f, 1.0f, 0.6f, 0.53f,
        0.8f, 0.8f, 1.0f, 0.46f,
        0.5f, 1.0f, 0.4f, 0.39f,
        0.5f, 0.8f, 1.0f, 0.31f,
        0.9f, 1.0f, 0.8f, 0.27f,
        1.0f, 0.8f, 0.4f, 0.22f,
        0.9f, 0.7f, 0.7f, 0.15f,
    };
    memcpy(f.ghost_tints, ghosts, sizeof(ghosts));
}

uint32_t post_core_clamp_settings(ages_post_settings* settings)
{
    uint32_t changed = 0u;
    changed |= clamp_block(settings->exposure, clamp_exposure, AGES_POST_FEATURE_EXPOSURE);
    changed |= clamp_block(settings->local_exposure, clamp_local, AGES_POST_FEATURE_LOCAL_EXPOSURE);
    changed |= clamp_block(settings->depth_of_field, clamp_dof, AGES_POST_FEATURE_DEPTH_OF_FIELD);
    changed |= clamp_block(settings->bloom, clamp_bloom, AGES_POST_FEATURE_CONVOLUTION_BLOOM);
    changed |= clamp_block(settings->flares, clamp_flares, AGES_POST_FEATURE_LENS_FLARES);
    return changed;
}
