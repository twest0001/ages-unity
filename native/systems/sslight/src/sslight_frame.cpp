// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// build_frame: sizes, passes, histories, shadow dispatch lists and the GPU
// constant block of one view.
#include <math.h>

#include "sslight_internal.hpp"

namespace ages {
namespace sslight {
namespace {

// ---- 4x4, column-major, column vectors: m[col * 4 + row] ---------------------

void mul(const float a[16], const float b[16], float out[16])
{
    float r[16];
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            r[col * 4 + row] = a[row] * b[col * 4] + a[4 + row] * b[col * 4 + 1] +
                               a[8 + row] * b[col * 4 + 2] + a[12 + row] * b[col * 4 + 3];
    memcpy(out, r, sizeof(r));
}

// Gauss-Jordan with partial pivoting, in double. False for a singular matrix.
bool invert(const float m[16], float out[16])
{
    double a[4][8];
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            a[row][col] = m[col * 4 + row];
            a[row][col + 4] = row == col ? 1.0 : 0.0;
        }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (fabs(a[r][c]) > fabs(a[pivot][c])) pivot = r;
        if (!(fabs(a[pivot][c]) > 1e-30)) return false;
        for (int k = 0; k < 8; ++k) {
            const double t = a[c][k];
            a[c][k] = a[pivot][k];
            a[pivot][k] = t;
        }
        const double inv = 1.0 / a[c][c];
        for (int k = 0; k < 8; ++k) a[c][k] *= inv;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
        }
    }
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) out[col * 4 + row] = float(a[row][col + 4]);
    return finite_all(out, 16);
}

void transform(const float m[16], const float v[4], float out[4])
{
    for (int row = 0; row < 4; ++row)
        out[row] = m[row] * v[0] + m[4 + row] * v[1] + m[8 + row] * v[2] + m[12 + row] * v[3];
}

// NDC offset of the jitter: rows x and y gain a multiple of the w row.
void add_jitter(float m[16], float dx, float dy)
{
    for (int col = 0; col < 4; ++col) {
        m[col * 4 + 0] += dx * m[col * 4 + 3];
        m[col * 4 + 1] += dy * m[col * 4 + 3];
    }
}

ages_sslight_f4 f4(float x, float y, float z, float w)
{
    const ages_sslight_f4 v = {x, y, z, w};
    return v;
}

ages_sslight_u4 u4(uint32_t x, uint32_t y, uint32_t z, uint32_t w)
{
    const ages_sslight_u4 v = {x, y, z, w};
    return v;
}

uint32_t next_pow2(uint32_t v)
{
    uint32_t p = 1u;
    while (p < v) p <<= 1;
    return p;
}

uint32_t floor_log2(uint32_t v)
{
    uint32_t n = 0u;
    while (v >>= 1) ++n;
    return n;
}

uint32_t half(uint32_t v) { return (v + 1u) / 2u; }

constexpr uint32_t kMaxDimension = 16384u;

ages_result check_input(const ages_sslight_frame_input* in)
{
    if (in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_SSLIGHT_FRAME_INPUT_VERSION) return AGES_ERR_VERSION;
    if (!finite_all(in->camera_relative_to_view, 16) || !finite_all(in->view_to_clip, 16))
        return AGES_ERR_INVALID_ARG;
    for (int i = 0; i < 3; ++i)
        if (!__builtin_isfinite(in->camera_position[i])) return AGES_ERR_INVALID_ARG;
    if (!finite_f(in->jitter_pixels.x) || !finite_f(in->jitter_pixels.y) || !finite_f(in->delta_time))
        return AGES_ERR_INVALID_ARG;
    if (!(in->pre_exposure > 0.0f) || !finite_f(in->pre_exposure)) return AGES_ERR_INVALID_ARG;
    if (!in->viewport_width || !in->viewport_height || in->viewport_width > in->buffer_width ||
        in->viewport_height > in->buffer_height || in->buffer_width > kMaxDimension ||
        in->buffer_height > kMaxDimension)
        return AGES_ERR_INVALID_ARG;
    if (in->light_count > AGES_SSLIGHT_MAX_SHADOW_LIGHTS) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < in->light_count; ++i) {
        const ages_sslight_shadow_light& l = in->lights[i];
        if (l.kind != AGES_SSLIGHT_LIGHT_DIRECTIONAL && l.kind != AGES_SSLIGHT_LIGHT_POSITIONAL)
            return AGES_ERR_INVALID_ARG;
        if (!finite_f(l.vector.x) || !finite_f(l.vector.y) || !finite_f(l.vector.z) || !finite_f(l.length) ||
            !finite_f(l.intensity))
            return AGES_ERR_INVALID_ARG;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_sslight_view view,
                                  const ages_sslight_frame_input* in, ages_sslight_frame_output* out,
                                  ages_sslight_gpu_constants* constants)
{
    if (!ctx || !in || !out || !constants) return AGES_ERR_INVALID_ARG;
    View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_SSLIGHT_FRAME_OUTPUT_VERSION) return AGES_ERR_VERSION;
    const ages_result checked = check_input(in);
    if (checked != AGES_OK) return checked;

    const ages_sslight_settings& s = v->settings;
    const float m_to_world = 1.0f / ctx->host.space().meters_per_unit;
    const uint32_t clip = in->clip_flags;
    const bool ortho = (clip & AGES_SSLIGHT_CLIP_ORTHOGRAPHIC) != 0u;
    const uint32_t vw = in->viewport_width, vh = in->viewport_height;

    // ---- matrices and depth reconstruction (view space: z forward) -----------
    const float* p = in->view_to_clip;
    const float p00 = p[0], p11 = p[5], p22 = p[10], p23 = p[14], p32 = p[11], p33 = p[15];
    const float a = (clip & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) ? 1.0f : 2.0f;  // ndc_z = a * depth + b
    const float b = (clip & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) ? 0.0f : -1.0f;
    float depth_x, depth_y;
    ages_sslight_f4 unproject;
    if (!(fabsf(p00) > 0.0f) || !(fabsf(p11) > 0.0f)) return AGES_ERR_INVALID_ARG;
    if (ortho) {
        if (!(fabsf(p22) > 0.0f)) return AGES_ERR_INVALID_ARG;
        depth_x = a * p33 / p22;
        depth_y = (b * p33 - p23) / p22;
        unproject = f4(p33 / p00, p33 / p11, -p[12] / p00, -p[13] / p11);
    } else {
        if (!(fabsf(p23) > 0.0f) || !(fabsf(p32) > 0.0f)) return AGES_ERR_INVALID_ARG;
        depth_x = a * p32 / p23;
        depth_y = (b * p32 - p22) / p23;
        unproject = f4(p32 / p00, p32 / p11, -p[8] / p00, -p[9] / p11);
    }

    float view_to_clip[16];
    memcpy(view_to_clip, p, sizeof(view_to_clip));
    add_jitter(view_to_clip, 2.0f * in->jitter_pixels.x / float(vw), 2.0f * in->jitter_pixels.y / float(vh));

    float clip_to_view[16], clip_to_view_unjittered[16], view_to_cr[16];
    if (!invert(view_to_clip, clip_to_view) || !invert(p, clip_to_view_unjittered) ||
        !invert(in->camera_relative_to_view, view_to_cr))
        return AGES_ERR_INVALID_ARG;

    // ---- histories and sizes --------------------------------------------------
    const bool first = v->frames_built == 0u;
    const bool cut = first || (in->flags & AGES_SSLIGHT_FRAME_CAMERA_CUT) != 0u;
    const bool ao = (s.effects & AGES_SSLIGHT_EFFECT_AO) != 0u;
    const bool shadows = (s.effects & AGES_SSLIGHT_EFFECT_SHADOWS) != 0u && in->light_count > 0u;
    const bool ssr = (s.effects & AGES_SSLIGHT_EFFECT_SSR) != 0u;
    const bool sss = (s.effects & AGES_SSLIGHT_EFFECT_SSS) != 0u && ctx->profiles.size() > 0u;
    const bool ao_half = (s.ao_flags & AGES_SSLIGHT_AO_HALF_RES) != 0u;
    const bool ssr_half = (s.ssr_flags & AGES_SSLIGHT_SSR_HALF_RES) != 0u;
    const bool sss_half = (s.sss_flags & AGES_SSLIGHT_SSS_HALF_RES) != 0u;

    ages_sslight_resource_sizes sizes = {};
    if (ao || ssr) {
        sizes.hzb_width = next_pow2(vw) > 1u ? next_pow2(vw) >> 1 : 1u;
        sizes.hzb_height = next_pow2(vh) > 1u ? next_pow2(vh) >> 1 : 1u;
        const uint32_t larger = sizes.hzb_width > sizes.hzb_height ? sizes.hzb_width : sizes.hzb_height;
        sizes.hzb_mips = floor_log2(larger) > 1u ? floor_log2(larger) : 1u;
    }
    if (ao) {
        sizes.ao_width = ao_half ? half(vw) : vw;
        sizes.ao_height = ao_half ? half(vh) : vh;
    }
    if (shadows) {
        sizes.shadow_width = vw;
        sizes.shadow_height = vh;
    }
    if (ssr) {
        sizes.ssr_width = ssr_half ? half(vw) : vw;
        sizes.ssr_height = ssr_half ? half(vh) : vh;
        sizes.ssr_tiles_x = (vw + 7u) / 8u;
        sizes.ssr_tiles_y = (vh + 7u) / 8u;
    }
    if (sss) {
        sizes.sss_width = sss_half ? half(vw) : vw;
        sizes.sss_height = sss_half ? half(vh) : vh;
    }
    sizes.profile_rows = ctx->profile_rows();

    const bool resized = first || memcmp(&sizes, &v->sizes, sizeof(sizes)) != 0;
    uint32_t history = (cut || resized) ? 0u : v->history_flags;

    uint32_t dirty = resized ? AGES_SSLIGHT_DIRTY_RESOURCES : 0u;
    uint32_t passes = 0u;
    uint32_t next_history = 0u;
    if (ao || ssr) passes |= AGES_SSLIGHT_PASS_HZB;
    if (ao) {
        // The spatial pass also decodes the AO and applies power and intensity, so
        // it always runs; AGES_SSLIGHT_AO_SPATIAL only turns its filtering on.
        passes |= AGES_SSLIGHT_PASS_AO | AGES_SSLIGHT_PASS_AO_SPATIAL;
        if (s.ao_flags & AGES_SSLIGHT_AO_TEMPORAL) {
            passes |= AGES_SSLIGHT_PASS_AO_TEMPORAL;
            next_history |= AGES_SSLIGHT_HISTORY_AO;
            if (!(history & AGES_SSLIGHT_HISTORY_AO)) dirty |= AGES_SSLIGHT_DIRTY_AO_HISTORY;
        }
        if (ao_half) passes |= AGES_SSLIGHT_PASS_AO_UPSAMPLE;
    }
    if (ssr) {
        // Rays sample last frame's colour: the first frame only records it.
        passes |= AGES_SSLIGHT_PASS_COLOR_HISTORY;
        next_history |= AGES_SSLIGHT_HISTORY_COLOR;
        if (history & AGES_SSLIGHT_HISTORY_COLOR) {
            passes |= AGES_SSLIGHT_PASS_SSR;
            if (s.ssr_flags & AGES_SSLIGHT_SSR_TEMPORAL) {
                passes |= AGES_SSLIGHT_PASS_SSR_TEMPORAL;
                next_history |= AGES_SSLIGHT_HISTORY_SSR;
                if (!(history & AGES_SSLIGHT_HISTORY_SSR)) dirty |= AGES_SSLIGHT_DIRTY_SSR_HISTORY;
            }
        } else {
            dirty |= AGES_SSLIGHT_DIRTY_COLOR_HISTORY;
        }
    }
    if (sss) passes |= AGES_SSLIGHT_PASS_SSS;
    if (v->profile_version_seen != ctx->profile_version) dirty |= AGES_SSLIGHT_DIRTY_PROFILES;

    // ---- GPU constants ---------------------------------------------------------
    ages_sslight_gpu_constants c;
    memset(&c, 0, sizeof(c));
    memcpy(c.view.cr_to_view.m, in->camera_relative_to_view, sizeof(c.view.cr_to_view.m));
    memcpy(c.view.view_to_clip.m, view_to_clip, sizeof(view_to_clip));
    memcpy(c.view.clip_to_view.m, clip_to_view, sizeof(clip_to_view));
    memcpy(c.view.view_to_cr.m, view_to_cr, sizeof(view_to_cr));
    {
        // clip -> view -> cr -> previous cr -> previous view -> previous clip
        const float* prev_cr_to_view = first ? in->camera_relative_to_view : v->prev_cr_to_view;
        const float* prev_view_to_clip = first ? p : v->prev_view_to_clip;
        float move[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        for (int i = 0; i < 3 && !first; ++i) move[12 + i] = float(in->camera_position[i] - v->prev_camera[i]);
        float m[16];
        mul(view_to_cr, clip_to_view_unjittered, m);
        mul(move, m, m);
        mul(prev_cr_to_view, m, m);
        mul(prev_view_to_clip, m, c.view.clip_to_prev_clip.m);
    }
    c.view.viewport = f4(float(vw), float(vh), 1.0f / float(vw), 1.0f / float(vh));
    c.view.buffer = f4(float(in->buffer_width), float(in->buffer_height), 1.0f / float(in->buffer_width),
                       1.0f / float(in->buffer_height));
    c.view.depth = f4(depth_x, depth_y, ortho ? 1.0f : 0.0f, (clip & AGES_SSLIGHT_CLIP_REVERSED_Z) ? 0.0f : 1.0f);
    c.view.unproject = unproject;
    c.view.jitter = f4(in->jitter_pixels.x, in->jitter_pixels.y, first ? 0.0f : v->prev_jitter[0],
                       first ? 0.0f : v->prev_jitter[1]);
    c.view.scales = f4(in->pre_exposure, 1.0f / in->pre_exposure,
                       first ? in->pre_exposure : v->prev_pre_exposure, m_to_world);
    c.view.frame = u4(in->frame_index, in->frame_index % 8u, clip, passes);

    if (sizes.hzb_width) {
        c.hzb.scale = f4(float(vw) / float(2u * sizes.hzb_width), float(vh) / float(2u * sizes.hzb_height),
                         1.0f / float(sizes.hzb_width), 1.0f / float(sizes.hzb_height));
        c.hzb.info = u4(sizes.hzb_width, sizes.hzb_height, sizes.hzb_mips, 0u);
    }

    if (ao) {
        static const uint32_t taps[5] = {4u, 6u, 8u, 12u, 20u};
        ages_sslight_epic_gtao_input g = {};
        g.frame = in->frame_index;
        g.dest_width = sizes.ao_width;
        g.dest_height = sizes.ao_height;
        g.num_angles = s.ao_num_angles;
        g.thickness_blend = s.ao_thickness_blend;
        g.falloff_end = s.ao_falloff_end_m * m_to_world;
        g.falloff_start_ratio = s.ao_falloff_start_ratio;
        g.temporal_weight = s.ao_temporal_weight;
        ages_sslight_epic_gtao_params(&g, c.ao.gtao);
        const float radius_cm = s.ao_fade_radius_m * 100.0f;
        const float fade_radius = (radius_cm > 1.0f ? s.ao_fade_radius_m : 0.01f) * m_to_world;  // AGES-AXIS-OK: UE floors the radius at 1 cm
        c.ao.params = f4(s.ao_intensity, s.ao_power, s.ao_bias_m * m_to_world, s.ao_radius_m * m_to_world);
        c.ao.fade = f4(1.0f / fade_radius, -(s.ao_fade_distance_m * m_to_world - fade_radius) / fade_radius,
                       s.ao_temporal_weight, float(sizes.ao_height) * fabsf(p00));  // UE: InvTanHalfFov.X
        c.ao.info = u4(s.ao_flags, taps[s.ao_tap_level], uint32_t(s.ao_filter_width), ao_half ? 2u : 1u);
    }

    // ---- screen-space shadows --------------------------------------------------
    ages_sslight_frame_output result;
    memset(&result, 0, sizeof(result));
    c.shadow.params = f4(s.shadow_surface_thickness, s.shadow_bilinear_threshold, s.shadow_contrast,
                         float(s.shadow_ray_steps));
    c.shadow.intensity = f4(s.shadow_casting_intensity, s.shadow_non_casting_intensity,
                            s.shadow_fade_start_m * m_to_world, 1.0f / (s.shadow_fade_length_m * m_to_world));
    if (shadows) {
        const bool in_world = (s.shadow_flags & AGES_SSLIGHT_SHADOW_LENGTH_IN_WORLD) != 0u;
        for (uint32_t i = 0; i < in->light_count; ++i) {
            const ages_sslight_shadow_light& l = in->lights[i];
            const bool directional = l.kind == AGES_SSLIGHT_LIGHT_DIRECTIONAL;
            float length = l.length > 0.0f ? l.length : s.shadow_length;
            if (in_world) length *= m_to_world;
            const float world[4] = {l.vector.x, l.vector.y, l.vector.z, directional ? 0.0f : 1.0f};
            float in_view[4];
            transform(in->camera_relative_to_view, world, in_view);
            c.shadow.lights[i] = f4(in_view[0], in_view[1], in_view[2], directional ? length : -length);

            ages_sslight_light_shadow& shadow = result.shadows[i];
            if (directional && (s.shadow_flags & AGES_SSLIGHT_SHADOW_BEND)) {
                float light_clip[4];
                transform(view_to_clip, in_view, light_clip);
                // Bend expects texture row 0 at NDC y = +1.
                if (!(clip & AGES_SSLIGHT_CLIP_UV_Y_DOWN)) light_clip[1] = -light_clip[1];
                const int32_t viewport[2] = {int32_t(vw), int32_t(vh)};
                const int32_t min_bounds[2] = {0, 0};
                ages_sslight_epic_bend_dispatch(light_clip, viewport, min_bounds, viewport,
                                                (clip & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) ? 0 : 1, &shadow);
                passes |= AGES_SSLIGHT_PASS_SHADOW_BEND;
            } else {
                shadow.technique = AGES_SSLIGHT_TECHNIQUE_MARCH;
                passes |= AGES_SSLIGHT_PASS_SHADOW_MARCH;
            }
        }
        c.shadow.info = u4(in->light_count, uint32_t(s.shadow_intensity_mode), s.shadow_flags, 0u);
        c.view.frame.w = passes;
    }

    if (ssr) {
        uint32_t steps = 0u, rays = 0u;
        ages_sslight_epic_ssr_tier(s.ssr_quality, &steps, &rays);
        c.ssr.params = f4(s.ssr_intensity,
                          ages_sslight_epic_ssr_roughness_mask_scale(s.ssr_max_roughness, s.ssr_quality),
                          ages_sslight_epic_ssr_frame_random(in->frame_index), s.ssr_temporal_weight);
        c.ssr.info = u4(uint32_t(s.ssr_quality), steps, rays, s.ssr_flags);
    }

    if (sss) {
        static const uint32_t offsets[3] = {AGES_SSLIGHT_ROW_KERNEL0, AGES_SSLIGHT_ROW_KERNEL1,
                                            AGES_SSLIGHT_ROW_KERNEL2};
        static const uint32_t counts[3] = {13u, 9u, 6u};
        c.sss.params = f4(s.sss_scale, 0.5f * float(vh) * fabsf(p11), 0.01f * m_to_world, 0.0f);  // AGES-AXIS-OK: cm to m
        c.sss.info = u4(offsets[s.sss_kernel], counts[s.sss_kernel], s.sss_flags, sizes.profile_rows);
    }

    // ---- outputs and view state ------------------------------------------------
    result.size = sizeof(result);
    result.version = AGES_SSLIGHT_FRAME_OUTPUT_VERSION;
    result.dirty = dirty;
    result.passes = passes;
    result.sizes = sizes;
    result.history_index = v->frames_built & 1u;
    result.profile_version = ctx->profile_version;
    result.shadow_light_count = shadows ? in->light_count : 0u;
    *out = result;
    *constants = c;

    ++v->frames_built;
    v->history_flags = next_history;
    v->sizes = sizes;
    v->profile_version_seen = ctx->profile_version;
    memcpy(v->prev_cr_to_view, in->camera_relative_to_view, sizeof(v->prev_cr_to_view));
    memcpy(v->prev_view_to_clip, p, sizeof(v->prev_view_to_clip));
    memcpy(v->prev_camera, in->camera_position, sizeof(v->prev_camera));
    v->prev_jitter[0] = in->jitter_pixels.x;
    v->prev_jitter[1] = in->jitter_pixels.y;
    v->prev_pre_exposure = in->pre_exposure;
    return AGES_OK;
}

}  // namespace sslight
}  // namespace ages
