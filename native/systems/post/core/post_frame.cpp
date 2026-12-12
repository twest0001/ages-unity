// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// post_frame.cpp - one view's frame: which passes run, resource sizes, dirty
// bits, exposure and the GPU constant block. The ported maths and enable rules
// are under epic/. Unlike upstream, lens flares do not need bloom to be on,
// because here they read the scene colour. Not compiled or tested yet.

#include "post/post_core.h"

#include "epic/post_epic.hpp"

#include <math.h>
#include <string.h>

namespace {

constexpr uint32_t kDofTile = 8u;      // DiaphragmDOF kCocTileSize
constexpr uint32_t kBlurredTile = 32u; // scene downsample used for the blurred luminance (1/32)
constexpr uint32_t kFlareDivisor = 4u; // downsample stage of r.LensFlareQuality 2
constexpr uint32_t kMaxView = 32768u;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
uint32_t div_up(uint32_t a, uint32_t b) { return (a + b - 1u) / b; }
float to_f(uint32_t v) { return static_cast<float>(v); }

ages_post_f4 f4(float x, float y, float z, float w) { return ages_post_f4{x, y, z, w}; }
ages_post_u4 u4(uint32_t x, uint32_t y, uint32_t z, uint32_t w) { return ages_post_u4{x, y, z, w}; }

uint32_t float_bits(float v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    return u;
}

// FNV-1a over words; never 0, which means "nothing built".
uint32_t key_of(const uint32_t* words, uint32_t count)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t b = 0; b < 4u; ++b) h = (h ^ ((words[i] >> (8u * b)) & 0xFFu)) * 16777619u;
    return h != 0u ? h : 1u;
}

} // namespace

void post_core_frame(const post_core_frame_args* args, post_core_view* view,
                     ages_post_frame_output* out, ages_post_gpu_constants* c)
{
    const ages_post_frame_input& in = *args->input;
    const ages_post_quality& q = *args->quality;
    ages_post_settings s = *args->settings;
    post_core_clamp_settings(&s);

    const uint32_t w = in.view_width < kMaxView ? in.view_width : kMaxView;
    const uint32_t h = in.view_height < kMaxView ? in.view_height : kMaxView;
    const uint32_t features = (w != 0u && h != 0u) ? (s.features & q.feature_mask) : 0u;
    const bool cut = (in.flags & AGES_POST_FRAME_CAMERA_CUT) != 0u || view->history_valid == 0u;
    const float mpu = args->meters_per_unit;

    const ages_post_exposure_settings& e = s.exposure;
    const ages_post_local_exposure_settings& l = s.local_exposure;
    const ages_post_dof_settings& d = s.depth_of_field;
    const ages_post_bloom_settings& b = s.bloom;
    const ages_post_flare_settings& f = s.flares;

    const bool dof = (features & AGES_POST_FEATURE_DEPTH_OF_FIELD) != 0u && post_epic::depth_of_field_enabled(d) &&
                     (in.flags & AGES_POST_FRAME_ORTHOGRAPHIC) == 0u && in.horizontal_fov > 0.0f &&
                     in.horizontal_fov < 3.1f;
    const bool expo = (features & AGES_POST_FEATURE_EXPOSURE) != 0u;
    const bool histogram = expo && e.method == AGES_POST_EXPOSURE_HISTOGRAM;
    const bool local = (features & AGES_POST_FEATURE_LOCAL_EXPOSURE) != 0u &&
                       (l.highlight_contrast != 1.0f || l.shadow_contrast != 1.0f || l.detail_strength != 1.0f);
    const bool bloom = (features & AGES_POST_FEATURE_CONVOLUTION_BLOOM) != 0u && b.intensity > 0.0f;
    const bool flares = (features & AGES_POST_FEATURE_LENS_FLARES) != 0u && post_epic::lens_flares_enabled(f);

    uint32_t passes = 0u;
    if (dof) passes |= AGES_POST_PASS_DEPTH_OF_FIELD;
    if (dof && q.dof_scatter != 0u && q.dof_max_scatter_sprites != 0u) passes |= AGES_POST_PASS_DOF_SCATTER;
    if (histogram) passes |= AGES_POST_PASS_HISTOGRAM;
    if (local) passes |= AGES_POST_PASS_LOCAL_EXPOSURE;
    if (expo || local) passes |= AGES_POST_PASS_APPLY_EXPOSURE;
    if (bloom) passes |= AGES_POST_PASS_BLOOM;
    if (bloom && b.dirt_intensity > 0.0f) passes |= AGES_POST_PASS_DIRT_MASK;
    if (flares) passes |= AGES_POST_PASS_LENS_FLARES;

    // Exposure.
    float exposure = 1.0f;
    if (expo && e.method == AGES_POST_EXPOSURE_MANUAL) {
        exposure = post_epic::manual_exposure(e, d);
    } else if (histogram) {
        if (in.last_exposure > 0.0f) exposure = clampf(in.last_exposure, 1.0e-20f, 1.0e20f);
        else if (view->exposure > 0.0f) exposure = view->exposure;
    }
    const float exposure_ev100 = -log2f(exposure);

    // Sizes.
    ages_post_sizes sizes;
    memset(&sizes, 0, sizeof(sizes));
    const float width = to_f(w);
    const float max_coc = q.dof_max_coc_percent * 0.01f * width;
    float coc_infinity = 0.0f;
    if (dof) {
        sizes.dof_gather_width = div_up(w, q.dof_gather_divisor);
        sizes.dof_gather_height = div_up(h, q.dof_gather_divisor);
        sizes.dof_tile_width = div_up(w, kDofTile);
        sizes.dof_tile_height = div_up(h, kDofTile);
        sizes.dof_max_scatter_sprites = (passes & AGES_POST_PASS_DOF_SCATTER) != 0u ? q.dof_max_scatter_sprites : 0u;
        sizes.dof_bokeh_lut_size = post_epic::bokeh_lut_size(post_epic::compile_bokeh_model(d));
        coc_infinity = post_core_coc_radius_px(&d, &in, 1.0e9f);
    }
    if (histogram) sizes.histogram_buckets = AGES_POST_HISTOGRAM_BUCKETS;
    if (local) {
        sizes.grid_width = div_up(w, q.local_exposure_grid_tile);
        sizes.grid_height = div_up(h, q.local_exposure_grid_tile);
        sizes.grid_depth = q.local_exposure_grid_depth;
        sizes.blurred_width = div_up(w, kBlurredTile);
        sizes.blurred_height = div_up(h, kBlurredTile);
    }
    if (bloom) {
        post_epic::bloom_fft_size(w, h, q.bloom_resolution_divisor, b.size, b.buffer_scale, q.bloom_fft_max_size,
                                  &sizes.bloom_fft_width, &sizes.bloom_fft_height);
    }
    if (flares) {
        sizes.flare_width = div_up(w, kFlareDivisor);
        sizes.flare_height = div_up(h, kFlareDivisor);
    }

    // Dirty bits.
    uint32_t dirty = 0u;
    if (cut) dirty |= AGES_POST_DIRTY_HISTORY | AGES_POST_DIRTY_EXPOSURE_RESET;
    if (memcmp(&sizes, &view->sizes, sizeof(sizes)) != 0) dirty |= AGES_POST_DIRTY_RESOURCES;
    if (dof) {
        const uint32_t words[] = {static_cast<uint32_t>(d.blade_count), float_bits(d.fstop), float_bits(d.min_fstop),
                                  float_bits(d.squeeze_factor), float_bits(d.barrel_radius),
                                  float_bits(d.barrel_length), sizes.dof_bokeh_lut_size};
        const uint32_t key = key_of(words, 7u);
        if (key != view->bokeh_key) dirty |= AGES_POST_DIRTY_BOKEH_LUT;
        view->bokeh_key = key;
    }
    if (bloom) {
        const uint32_t words[] = {b.kernel_id,          b.kernel_width,
                                  b.kernel_height,      float_bits(b.size),
                                  float_bits(b.center_u), float_bits(b.center_v),
                                  float_bits(b.buffer_scale), w, h,
                                  sizes.bloom_fft_width, sizes.bloom_fft_height};
        const uint32_t key = key_of(words, 11u);
        if (key != view->kernel_key) dirty |= AGES_POST_DIRTY_BLOOM_KERNEL;
        view->kernel_key = key;
    }

    // Constants: every byte, zero for features that are off.
    memset(c, 0, sizeof(*c));
    const float inv_w = w != 0u ? 1.0f / width : 0.0f;
    const float inv_h = h != 0u ? 1.0f / to_f(h) : 0.0f;
    const float bw = to_f(in.buffer_width), bh = to_f(in.buffer_height);
    const float dt = clampf(in.delta_time, 0.0f, 10.0f);
    c->view.view_size = f4(width, to_f(h), inv_w, inv_h);
    c->view.buffer_size = f4(bw, bh, bw > 0.0f ? 1.0f / bw : 0.0f, bh > 0.0f ? 1.0f / bh : 0.0f);
    c->view.depth_params = f4(in.depth_params[0], in.depth_params[1], in.depth_params[2], in.depth_params[3]);
    c->view.time = f4(dt, 1.0f / mpu, 0.0f, 0.0f);
    c->view.frame = u4(in.frame_index, in.flags, passes, 0u);

    // Local exposure uses the histogram mapping too.
    if (expo || local) post_epic::exposure_constants(e, d, cut, &c->exposure);

    if (local) {
        c->local_exposure.contrast =
            f4(l.highlight_contrast, l.shadow_contrast, l.detail_strength, exp2f(l.middle_grey_bias_ev));
        c->local_exposure.threshold = f4(l.highlight_threshold, l.shadow_threshold, l.highlight_threshold_strength,
                                         l.shadow_threshold_strength);
        c->local_exposure.blur = f4(l.blurred_luminance_blend, 0.005f * l.blurred_luminance_kernel_percent * width,
                                    e.histogram_min_ev100, e.histogram_max_ev100);
        c->local_exposure.grid = u4(sizes.grid_width, sizes.grid_height, sizes.grid_depth, q.local_exposure_grid_tile);
    }

    if (dof) {
        const post_epic::bokeh_model bokeh = post_epic::compile_bokeh_model(d);
        c->dof.coc = f4(coc_infinity, d.focal_distance_m / mpu, max_coc,
                        coc_infinity < max_coc ? coc_infinity : max_coc);
        c->dof.depth_blur = f4(d.depth_blur_radius_px / 1920.0f * 2.0f * width,
                               mpu / (d.depth_blur_km_for_50 * 1000.0f), d.squeeze_factor, d.aspect_ratio_scalar);
        c->dof.aperture = f4(to_f(static_cast<uint32_t>(bokeh.blade_count)), bokeh.rotation,
                             to_f(static_cast<uint32_t>(bokeh.shape)), d.fstop);
        c->dof.blades = f4(bokeh.circumscribed, bokeh.incircle, bokeh.blade_radius, bokeh.blade_center_offset);
        c->dof.petzval = f4(d.petzval_bokeh, d.petzval_falloff, d.petzval_box_extent_x, d.petzval_box_extent_y);
        c->dof.barrel = f4(d.petzval_box_radius, d.barrel_radius, d.barrel_length, 0.0f);
        c->dof.gather = u4(sizes.dof_gather_width, sizes.dof_gather_height, q.dof_gather_rings, q.dof_gather_divisor);
        c->dof.tiles = u4(sizes.dof_tile_width, sizes.dof_tile_height, sizes.dof_max_scatter_sprites,
                          sizes.dof_bokeh_lut_size);
    }

    if (bloom) {
        c->bloom.setup = f4(b.intensity, b.scatter_dispersion, b.size, b.buffer_scale);
        c->bloom.kernel_info = f4(b.center_u, b.center_v, to_f(b.kernel_width), to_f(b.kernel_height));
        c->bloom.prefilter = f4(b.prefilter_min, b.prefilter_max, b.prefilter_mult, 0.0f);
        c->bloom.dirt = f4(b.dirt_tint[0], b.dirt_tint[1], b.dirt_tint[2], b.dirt_intensity);
        c->bloom.fft = u4(sizes.bloom_fft_width, sizes.bloom_fft_height, q.bloom_resolution_divisor, 0u);
    }

    if (flares) {
        c->flares.tint = f4(f.tint[0], f.tint[1], f.tint[2], f.intensity);
        c->flares.setup = f4(0.01f * f.bokeh_size_percent * to_f(sizes.flare_width), f.threshold, to_f(sizes.flare_width),
                             to_f(sizes.flare_height));
        for (uint32_t i = 0; i < AGES_POST_LENS_FLARE_COUNT; ++i) c->flares.ghosts[i] = post_epic::lens_flare_ghost(f, i);
    }

    out->passes = passes;
    out->dirty = dirty;
    out->exposure = exposure;
    out->exposure_ev100 = exposure_ev100;
    out->max_foreground_coc_px = dof ? max_coc : 0.0f;
    out->max_background_coc_px = dof ? c->dof.coc.w : 0.0f;
    out->sizes = sizes;

    ++view->frames;
    view->history_valid = 1u;
    view->passes = passes;
    view->exposure = exposure;
    view->exposure_ev100 = exposure_ev100;
    view->sizes = sizes;
}
