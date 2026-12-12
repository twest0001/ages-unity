// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// post_math.cpp - the core's queries and the quality block. The algorithms ported
// from the engine are under epic/. Not compiled or tested yet.

#include "post/post_core.h"

#include "ages/core/dmath.hpp"
#include "epic/post_epic.hpp"

#include <math.h>
#include <string.h>

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
uint32_t clampu(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

uint32_t floor_pow2(uint32_t v)
{
    uint32_t p = 1u;
    while (p <= v / 2u) p *= 2u;
    return p;
}

} // namespace

// EV100 = log2(N^2 / t) - log2(ISO / 100), with shutter_speed = 1/t.
float post_core_camera_ev100(float fstop, float shutter_speed, float iso)
{
    const float n = clampf(fstop, 1.0f, 32.0f);
    const float s = clampf(shutter_speed, 0.01f, 8000.0f);
    const float i = clampf(iso, 1.0f, 1.0e6f);
    return log2f(n * n * s) - log2f(i / 100.0f);
}

// The ported circle-of-confusion model, in full-resolution pixels.
float post_core_coc_radius_px(const ages_post_dof_settings* dof, const ages_post_frame_input* input,
                              float view_depth_m)
{
    if (!post_epic::depth_of_field_enabled(*dof) || (input->flags & AGES_POST_FRAME_ORTHOGRAPHIC) != 0u) return 0.0f;
    if (!(input->horizontal_fov > 0.0f) || !(input->horizontal_fov < 3.1f)) return 0.0f;
    if (input->view_width == 0u || input->view_height == 0u) return 0.0f;

    ages_post_dof_settings d = *dof;
    d.fstop = clampf(d.fstop, 1.0f, 32.0f);
    d.sensor_width_mm = clampf(d.sensor_width_mm, 0.1f, 1.0e4f);
    d.focal_distance_m = clampf(d.focal_distance_m, 0.0f, 1.0e9f);
    d.squeeze_factor = clampf(d.squeeze_factor, 1.0f, 2.0f);
    d.aspect_ratio_scalar = clampf(d.aspect_ratio_scalar, 0.0f, 100.0f);
    d.depth_blur_km_for_50 = clampf(d.depth_blur_km_for_50, 0.000001f, 100.0f);
    d.depth_blur_radius_px = clampf(d.depth_blur_radius_px, 0.0f, 1.0e3f);
    float s = 0.0f, c = 1.0f;
    ages::dmath::sincos(0.5f * input->horizontal_fov, &s, &c);
    const float tan_half = s / c;
    if (!(tan_half > 1.0e-6f)) return 0.0f;

    const float width = static_cast<float>(input->view_width);
    const post_epic::coc_model m =
        post_epic::compile_coc_model(d, tan_half, width, static_cast<float>(input->view_height));
    const float depth = clampf(view_depth_m * 1000.0f, 1.0f, 1.0e12f);
    return width * clampf(post_epic::coc_radius(m, depth), -1.0f, 1.0f);
}

// The ported curve with no detail layer (a pixel equal to its neighbourhood),
// under a manual camera's exposure. `luminance_ev100` is log2 of the scene
// luminance, as the extended luminance range defines it.
float post_core_local_exposure_gain(const ages_post_settings* settings, float luminance_ev100)
{
    ages_post_settings s = *settings;
    post_core_clamp_settings(&s);
    const ages_post_exposure_settings& e = s.exposure;
    const ages_post_local_exposure_settings& l = s.local_exposure;

    const float exposure = post_epic::manual_exposure(e, s.depth_of_field);
    const float log_lum = clampf(luminance_ev100, -64.0f, 64.0f) + log2f(exposure);
    const float log_middle_grey = log2f(0.18f) + e.bias_ev + l.middle_grey_bias_ev;
    const float gain = post_epic::log_local_exposure(l, log_lum, log_lum, log_middle_grey);
    return exp2f(clampf(gain, -32.0f, 32.0f));
}

void post_core_clamp_quality(ages_post_quality* q)
{
    q->size = sizeof(*q);
    q->version = AGES_POST_QUALITY_VERSION;
    q->feature_mask &= AGES_POST_FEATURE_DEPTH_OF_FIELD | AGES_POST_FEATURE_EXPOSURE |
                       AGES_POST_FEATURE_LOCAL_EXPOSURE | AGES_POST_FEATURE_CONVOLUTION_BLOOM |
                       AGES_POST_FEATURE_LENS_FLARES;
    q->dof_gather_divisor = clampu(q->dof_gather_divisor, 1u, 2u);
    q->dof_gather_rings = clampu(q->dof_gather_rings, 3u, 6u);
    q->dof_max_coc_percent = clampf(q->dof_max_coc_percent, 0.0f, 25.0f);
    q->dof_scatter = q->dof_scatter != 0u ? 1u : 0u;
    q->dof_max_scatter_sprites = clampu(q->dof_max_scatter_sprites, 0u, 1u << 20);
    q->local_exposure_grid_tile = clampu(q->local_exposure_grid_tile, 8u, 128u);
    q->local_exposure_grid_depth = clampu(q->local_exposure_grid_depth, 4u, 64u);
    q->bloom_fft_max_size = floor_pow2(clampu(q->bloom_fft_max_size, 64u, 4096u));
    q->bloom_resolution_divisor = floor_pow2(clampu(q->bloom_resolution_divisor, 1u, 4u));
    memset(q->reserved, 0, sizeof(q->reserved));
}

// DESKTOP follows the depth-of-field console-variable defaults where one is
// noted; every other value is ours.
void post_core_quality_preset(int32_t preset, ages_post_quality* out)
{
    memset(out, 0, sizeof(*out));
    out->feature_mask = 0xFFFFFFFFu;
    out->dof_gather_divisor = 2u;
    out->dof_gather_rings = 5u;       // r.DOF.Gather.RingCount
    out->dof_max_coc_percent = 2.5f;  // r.DOF.Kernel.Max{Fore,Back}groundRadius
    out->dof_scatter = 1u;
    out->dof_max_scatter_sprites = 65536u;
    out->local_exposure_grid_tile = 128u; // 64 texels of the half-resolution scene
    out->local_exposure_grid_depth = 32u; // BILATERAL_GRID_DEPTH
    out->bloom_fft_max_size = 4096u;      // GPUFFT::MaxScanLineLength
    out->bloom_resolution_divisor = 1u;   // r.Bloom.ScreenPercentage 100
    if (preset == AGES_POST_PRESET_LOW_END) {
        out->feature_mask = AGES_POST_FEATURE_DEPTH_OF_FIELD | AGES_POST_FEATURE_EXPOSURE |
                            AGES_POST_FEATURE_LENS_FLARES;
        out->dof_gather_rings = 3u;
        out->dof_max_coc_percent = 2.0f;
        out->dof_scatter = 0u;
        out->dof_max_scatter_sprites = 0u;
        out->local_exposure_grid_depth = 16u;
        out->bloom_fft_max_size = 512u;
        out->bloom_resolution_divisor = 4u;
    } else if (preset == AGES_POST_PRESET_CINEMATIC) {
        out->dof_gather_divisor = 1u;
        out->dof_gather_rings = 6u;
        out->dof_max_coc_percent = 5.0f;
        out->dof_max_scatter_sprites = 262144u;
        out->local_exposure_grid_tile = 64u;
        out->bloom_fft_max_size = 4096u;
        out->bloom_resolution_divisor = 1u;
    }
    post_core_clamp_quality(out);
}
