// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VolumetricCloudRendering.cpp
//             (InitVolumetricCloudsForViews: common parameters, shadow map and sky AO matrices,
//             reflection sample counts, aerial perspective fades);
//           Engine/Source/Runtime/Renderer/Private/VolumetricRenderTarget.cpp
//             (FVolumetricRenderTargetViewStateData::Initialise, UV scale and max, downsample factors);
//           Engine/Source/Runtime/Engine/Classes/Components/VolumetricCloudComponent.h (base sample counts);
//           Engine/Source/Runtime/Engine/Private/Components/SkyLightComponent.cpp (cloud AO defaults);
//           Engine/Source/Runtime/Core/Public/Math/OrthoMatrix.h (FReversedZOrthoMatrix)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes from the original: plain C writing our constant block; the light
 * matrices are built in UE coordinates from the host basis (so the literal Z up
 * and X fallback are the host's up and forward) in double precision and output
 * camera-relative, with an exact inverse; the render-target history is also
 * dropped when the resolution or mode changes, because hosts reallocate then;
 * sky-light cloud AO uses the component defaults; no material, empty space
 * skipping or debug paths. */
#include <math.h>
#include <string.h>

#include "ages/epic/ages_sky_epic.h"
#include "sky_epic_private.h"

#define AGES_SKY_CLOUD_BASE_VIEW_SAMPLES 96.0f
#define AGES_SKY_CLOUD_BASE_SHADOW_SAMPLES 10.0f
#define AGES_SKY_CLOUD_SHADOW_BASE_SAMPLES 16.0f
#define AGES_SKY_CLOUD_SHADOW_BASE_RESOLUTION 512.0f
#define AGES_SKY_CLOUD_AO_EXTENT_KM 150.0f
#define AGES_SKY_CLOUD_AO_STRENGTH 1.0f

/* ---- volumetric render target ------------------------------------------------ */

static uint32_t reconstruct_factor(uint32_t mode)
{
    return mode == AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT ? 2u : 1u;
}

static uint32_t trace_factor(uint32_t mode)
{
    switch (mode) {
    case 0u: return 2u;
    case 1u: return 2u;
    case 2u: return 4u;
    default: return 1u;
    }
}

void ages_sky_epic_vrt_step(ages_sky_epic_vrt_state* st, const ages_sky_quality* q, uint32_t full_width,
                            uint32_t full_height, uint32_t camera_cut)
{
    static const uint32_t dither_2x2[4] = {0, 2, 3, 1};
    static const uint32_t dither_4x4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

    const uint32_t mode = ages_sky_epic_clampu(q->cloud_rt_mode, 0u, 3u);
    const int fresh = camera_cut || st->full_width == 0u;
    const int changed = full_width != st->full_width || full_height != st->full_height || mode != st->mode;
    if (fresh) {
        st->frame_id = 0u;
        st->noise_frame_index = 0u;
    }
    st->mode = mode;
    st->current_rt = 1u - (st->current_rt & 1u);
    st->trace_downsample = trace_factor(mode);
    st->reconstruct_downsample = reconstruct_factor(mode);
    st->full_width = full_width;
    st->full_height = full_height;
    st->history_valid = !fresh && !changed;

    const uint32_t trace = st->trace_downsample;
    /* Wrapped: the pattern only uses the index modulo 1, 4 or 16. */
    st->noise_frame_index = (st->noise_frame_index + (st->frame_id == 0u ? 1u : 0u)) % 64u;
    st->frame_id = (st->frame_id + 1u) % (trace * trace);

    uint32_t local;
    if (trace == 2u)
        local = dither_2x2[st->frame_id];
    else if (trace == 4u)
        local = dither_4x4[st->frame_id];
    else
        local = st->frame_id;
    st->current_pixel_offset[0] = local % trace;
    st->current_pixel_offset[1] = local / trace;
    /* Modes 1 and 3 upsample without reconstruction: nothing to dither. */
    if (mode == 1u || mode == 3u) st->current_pixel_offset[0] = st->current_pixel_offset[1] = 0u;
}

/* ---- light-space matrices ------------------------------------------------------ */

typedef struct light_frame {
    double x[3], y[3], z[3]; /* view axes, UE coordinates */
    double eye[3];           /* UE coordinates, host units, camera-relative */
} light_frame;

static void cross_d(const double a[3], const double b[3], double out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static void normalize_d(double v[3])
{
    const double len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-12) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len; /* AGES-AXIS-OK: component of a unit vector */
    }
}

static double dot_d(const double a[3], const double b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* The camera and planet centre in UE coordinates, kilometres. */
static void camera_and_center_km(const ages_sky_epic_atmosphere_setup* s, const ages_sky_clouds* c,
                                 const ages_space* space, const double camera_position[3], double camera[3],
                                 double center[3], double* planet_radius_km)
{
    const double world_to_km = (double)space->meters_per_unit / 1000.0;
    ages_sky_epic_to_ue_d(space, camera_position, camera);
    for (int i = 0; i < 3; ++i) camera[i] *= world_to_km;
    if (s) {
        ages_sky_epic_to_ue_d(space, s->planet_center, center);
        for (int i = 0; i < 3; ++i) center[i] *= world_to_km;
        *planet_radius_km = s->bottom_radius_km;
    } else {
        center[0] = 0.0;
        center[1] = 0.0;
        center[2] = -(double)c->planet_radius_km; /* AGES-AXIS-OK: UE coordinates */
        *planet_radius_km = c->planet_radius_km;
    }
}

/* The planet surface under the camera, UE coordinates, kilometres. */
static void ground_anchor_km(const double camera[3], const double center[3], double radius_km, double anchor[3],
                             double normal[3])
{
    for (int i = 0; i < 3; ++i) normal[i] = camera[i] - center[i];
    if (!(dot_d(normal, normal) > 1e-18)) {
        normal[0] = 0.0;
        normal[1] = 0.0;
        normal[2] = 1.0; /* AGES-AXIS-OK: UE coordinates */
    }
    normalize_d(normal);
    for (int i = 0; i < 3; ++i) anchor[i] = center[i] + normal[i] * radius_km;
}

static void snap_world(double p[3], double snap)
{
    if (!(snap > 0.0)) return;
    /* Offset by half a cell so the grid does not snap around the origin. */
    for (int i = 0; i < 3; ++i) p[i] = floor((p[i] + 0.5 * snap) / snap) * snap;
}

/* FLookAtMatrix: z toward the target, x = up x z, y = z x x. */
static void look_along(light_frame* f, const double forward[3])
{
    memcpy(f->z, forward, sizeof(f->z)); /* AGES-AXIS-OK: view axis, not a component */
    normalize_d(f->z);                   /* AGES-AXIS-OK: view axis */
    const double up_ue[3] = {0.0, 0.0, 1.0};  /* AGES-AXIS-OK: UE coordinates */
    const double ahead[3] = {1.0, 0.0, 0.0};
    const double* up = fabs(dot_d(f->z, up_ue)) > 0.99 ? ahead : up_ue; /* AGES-AXIS-OK: view axis */
    cross_d(up, f->z, f->x); /* AGES-AXIS-OK: view axis */
    normalize_d(f->x);
    cross_d(f->z, f->x, f->y); /* AGES-AXIS-OK: view axis */
}

/* Orthographic, reversed depth: x, y = view / half_width, z = 1 - depth / far.
 * `snap` is added to clip x, y. Matrices are column-major, host axes. */
static void ortho_matrices(const light_frame* f, const ages_space* space, double half_width, double far_depth,
                           const double snap[2], float out_cr_to_clip[16], float out_clip_to_cr[16])
{
    double x[3], y[3], z[3], eye[3];
    ages_sky_epic_from_ue_d(space, f->x, x);
    ages_sky_epic_from_ue_d(space, f->y, y);
    ages_sky_epic_from_ue_d(space, f->z, z); /* AGES-AXIS-OK: view axis */
    ages_sky_epic_from_ue_d(space, f->eye, eye);

    double m[16];
    memset(m, 0, sizeof(m));
    for (int c = 0; c < 3; ++c) {
        m[c * 4 + 0] = x[c] / half_width;
        m[c * 4 + 1] = y[c] / half_width;
        m[c * 4 + 2] = -z[c] / far_depth; /* AGES-AXIS-OK: view depth row */
    }
    m[12] = -dot_d(f->x, f->eye) / half_width + snap[0];
    m[13] = -dot_d(f->y, f->eye) / half_width + snap[1];
    m[14] = 1.0 + dot_d(f->z, f->eye) / far_depth; /* AGES-AXIS-OK: view depth */
    m[15] = 1.0;
    for (int i = 0; i < 16; ++i) out_cr_to_clip[i] = (float)m[i];

    double inv[16];
    memset(inv, 0, sizeof(inv));
    for (int r = 0; r < 3; ++r) {
        inv[0 * 4 + r] = x[r] * half_width;
        inv[1 * 4 + r] = y[r] * half_width;
        inv[2 * 4 + r] = -z[r] * far_depth; /* AGES-AXIS-OK: view depth column */
        inv[3 * 4 + r] = eye[r] + z[r] * far_depth - x[r] * snap[0] * half_width - y[r] * snap[1] * half_width;
    }
    inv[15] = 1.0;
    for (int i = 0; i < 16; ++i) out_clip_to_cr[i] = (float)inv[i];
}

static uint32_t shadow_resolution(const ages_sky_light* light, const ages_sky_quality* q)
{
    uint32_t r = (uint32_t)(AGES_SKY_CLOUD_SHADOW_BASE_RESOLUTION * light->cloud_shadow_map_resolution_scale);
    if (r > q->cloud_shadow_map_max_resolution) r = q->cloud_shadow_map_max_resolution;
    return r ? r : 1u;
}

static void travel_direction_ue(const ages_space* space, const ages_sky_light* light, double out[3])
{
    const double toward[3] = {light->direction_to_light.x, light->direction_to_light.y,
                              light->direction_to_light.z}; /* AGES-AXIS-OK: vec3 copy */
    ages_sky_epic_to_ue_d(space, toward, out);
    for (int i = 0; i < 3; ++i) out[i] = -out[i];
    normalize_d(out);
}

void ages_sky_epic_cloud_shadow_matrices(const ages_sky_epic_atmosphere_setup* s, const ages_sky_clouds* c,
                                         const ages_sky_light* light, const ages_sky_quality* q,
                                         const ages_space* space, const double camera_position[3],
                                         uint32_t resolution, float out_cr_to_clip[16], float out_clip_to_cr[16],
                                         float out_light_pos_cr[3], float out_anchor_cr[3], float* out_far_depth_km)
{
    const double km_to_units = 1000.0 / (double)space->meters_per_unit;
    double camera[3], center[3], anchor[3], normal[3], travel[3], radius;
    camera_and_center_km(s, c, space, camera_position, camera, center, &radius);
    ground_anchor_km(camera, center, radius, anchor, normal);
    travel_direction_ue(space, light, travel);
    snap_world(anchor, q->cloud_shadow_map_snap_length_km);

    const double extent = light->cloud_shadow_extent_km;
    const double override_km = q->cloud_shadow_map_light_distance_override_km;
    const double distance = override_km > 0.0 ? override_km : extent * 2.0;
    const double far_km = distance * 2.0;

    light_frame f;
    look_along(&f, travel);
    double anchor_cr[3], world_origin_view[3];
    for (int i = 0; i < 3; ++i) {
        const double light_pos = anchor[i] - travel[i] * distance;
        anchor_cr[i] = (anchor[i] - camera[i]) * km_to_units;
        f.eye[i] = (light_pos - camera[i]) * km_to_units;
        world_origin_view[i] = -light_pos;
    }

    /* The matrix is given the diameter as its half width, so the map covers
     * twice the extent in each direction. */
    const double half_width_km = extent * 2.0;
    double snap[2] = {0.0, 0.0};
    if (q->cloud_flags & AGES_SKY_CLOUD_SHADOW_SNAP_TO_PIXEL) {
        /* Keep the world origin on a pixel (of half the map's resolution). */
        const double cells = (double)resolution * 0.25;
        const double clip[2] = {dot_d(f.x, world_origin_view) / half_width_km,
                                dot_d(f.y, world_origin_view) / half_width_km};
        for (int i = 0; i < 2; ++i) snap[i] = floor(clip[i] * cells + 0.5) / cells - clip[i];
    }

    ortho_matrices(&f, space, half_width_km * km_to_units, far_km * km_to_units, snap, out_cr_to_clip, out_clip_to_cr);

    double eye[3], ground[3];
    ages_sky_epic_from_ue_d(space, f.eye, eye);
    ages_sky_epic_from_ue_d(space, anchor_cr, ground);
    for (int i = 0; i < 3; ++i) {
        out_light_pos_cr[i] = (float)eye[i];
        out_anchor_cr[i] = (float)ground[i];
    }
    *out_far_depth_km = (float)far_km;
}

static void sky_ao_matrices(const ages_sky_epic_atmosphere_setup* s, const ages_sky_clouds* c, const ages_sky_quality* q,
                            const ages_space* space, const double camera_position[3], ages_sky_gpu_clouds* out)
{
    const double km_to_units = 1000.0 / (double)space->meters_per_unit;
    double camera[3], center[3], anchor[3], normal[3], radius;
    camera_and_center_km(s, c, space, camera_position, camera, center, &radius);
    ground_anchor_km(camera, center, radius, anchor, normal);
    snap_world(anchor, q->cloud_sky_ao_snap_length_km);

    /* Traced from above the layer toward the ground. */
    double trace[3];
    for (int i = 0; i < 3; ++i) trace[i] = center[i] - anchor[i];
    normalize_d(trace);
    const double depth_range =
        (double)c->layer_bottom_altitude_km + c->layer_height_km + (double)q->cloud_sky_ao_snap_length_km;
    const double far_km = 2.0 * depth_range;

    light_frame f;
    look_along(&f, trace);
    for (int i = 0; i < 3; ++i) f.eye[i] = (anchor[i] - trace[i] * depth_range - camera[i]) * km_to_units;

    const double snap[2] = {0.0, 0.0};
    ortho_matrices(&f, space, 2.0 * AGES_SKY_CLOUD_AO_EXTENT_KM * km_to_units, far_km * km_to_units, snap,
                   out->sky_ao_cr_to_clip.m, out->sky_ao_clip_to_cr.m);
    double dir[3];
    ages_sky_epic_from_ue_d(space, trace, dir);
    out->sky_ao_trace_dir = ages_sky_epic_f4((float)dir[0], (float)dir[1], (float)dir[2], 0.0f);
    out->sky_ao.x = (float)far_km;
}

/* ---- constants ------------------------------------------------------------------ */

static ages_sky_f4 size_f4(uint32_t w, uint32_t h)
{
    return ages_sky_epic_f4((float)w, (float)h, w ? 1.0f / (float)w : 0.0f, h ? 1.0f / (float)h : 0.0f);
}

static uint32_t divide_up(uint32_t a, uint32_t b)
{
    return a / b + (a % b ? 1u : 0u);
}

static void identity(float m[16])
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static float at_least(float v, float lo)
{
    return v > lo ? v : lo;
}

void ages_sky_epic_clouds_gpu(const ages_sky_clouds* c, const ages_sky_epic_atmosphere_setup* s,
                              const ages_sky_light* lights, uint32_t light_count, const ages_sky_quality* q,
                              const ages_space* space, const ages_sky_frame_input* in, int32_t view_kind,
                              const ages_sky_epic_vrt_state* vrt, ages_sky_gpu_clouds* out,
                              ages_sky_resource_sizes* sizes)
{
    memset(out, 0, sizeof(*out));
    const double mpu = space->meters_per_unit;
    const double km_to_units = 1000.0 / mpu;
    const int reflection = view_kind != AGES_SKY_VIEW_MAIN;

    /* Layer. */
    double camera[3], center[3], radius;
    camera_and_center_km(s, c, space, in->camera_position, camera, center, &radius);
    out->layer = ages_sky_epic_f4((float)radius, (float)(radius + c->layer_bottom_altitude_km),
                                  (float)(radius + c->layer_bottom_altitude_km + c->layer_height_km),
                                  c->enabled ? 1.0f : 0.0f);
    double center_cr[3], center_host[3];
    for (int i = 0; i < 3; ++i) center_cr[i] = center[i] - camera[i];
    ages_sky_epic_from_ue_d(space, center_cr, center_host);
    out->layer_center_km =
        ages_sky_epic_f4((float)center_host[0], (float)center_host[1], (float)center_host[2], 0.0f);
    out->ground_albedo = ages_sky_epic_f4(c->ground_albedo.r, c->ground_albedo.g, c->ground_albedo.b,
                                          1.0f - c->sky_light_cloud_bottom_occlusion);

    out->tracing = ages_sky_epic_f4((float)(c->tracing_start_distance_from_camera_km * km_to_units),
                                    (float)(c->tracing_start_max_distance_km * km_to_units),
                                    (float)(c->tracing_max_distance_km * km_to_units),
                                    (float)c->tracing_max_distance_mode);

    /* Sample counts; reflections and sky captures have their own budget. */
    const float view_scale = reflection ? c->reflection_view_sample_count_scale : c->view_sample_count_scale;
    const float view_max = reflection ? q->cloud_reflection_ray_sample_max_count : q->cloud_view_ray_sample_max_count;
    const float shadow_scale =
        reflection ? c->shadow_reflection_view_sample_count_scale : c->shadow_view_sample_count_scale;
    const float shadow_max =
        reflection ? q->cloud_shadow_reflection_ray_sample_max_count : q->cloud_shadow_view_ray_sample_max_count;
    const float max_distance_units =
        at_least((float)(q->cloud_distance_to_sample_max_count_km * km_to_units), (float)(0.01 / mpu));
    out->samples = ages_sky_epic_f4(
        (float)q->cloud_sample_clamp_count, (float)q->cloud_sample_min_count,
        at_least(fminf(AGES_SKY_CLOUD_BASE_VIEW_SAMPLES * view_scale, view_max), 2.0f), 1.0f / max_distance_units);
    out->shadow = ages_sky_epic_f4(
        at_least(fminf(AGES_SKY_CLOUD_BASE_SHADOW_SAMPLES * shadow_scale, shadow_max), 2.0f),
        (float)(at_least(c->shadow_tracing_distance_km, 0.1f) * km_to_units),
        ages_sky_epic_clampf(c->stop_tracing_transmittance_threshold, 0.0f, 1.0f),
        (float)(q->cloud_step_size_on_zero_conservative_density ? q->cloud_step_size_on_zero_conservative_density : 1u));

    /* Cloud shadow maps, one per light. */
    const float temporal_weight = ages_sky_epic_clampf(q->cloud_shadow_temporal_new_frame_weight, 0.0f, 1.0f);
    for (uint32_t i = 0; i < AGES_SKY_MAX_LIGHTS; ++i) {
        const ages_sky_light* light =
            i < light_count && (lights[i].flags & AGES_SKY_LIGHT_ENABLED) ? &lights[i] : 0;
        const uint32_t resolution = light ? shadow_resolution(light, q) : 32u;
        sizes->cloud_shadow_map[i] = resolution;
        out->shadow_map_size[i] = size_f4(resolution, resolution);
        out->scattered_luminance_scale[i] =
            light ? ages_sky_epic_f4(light->cloud_scattered_luminance_scale.r, light->cloud_scattered_luminance_scale.g,
                                     light->cloud_scattered_luminance_scale.b, 0.0f)
                  : ages_sky_epic_f4(1.0f, 1.0f, 1.0f, 0.0f);
        if (temporal_weight < 1.0f) {
            const uint32_t half = resolution > 1u ? resolution / 2u : 1u;
            const uint32_t status = in->frame_index % 4u;
            out->shadow_map_tracing_size[i] = size_f4(half, half);
            out->shadow_map_tracing_scale_offset[i] =
                ages_sky_epic_f4(2.0f, 2.0f, status == 1u || status == 2u ? 1.0f : 0.0f,
                                 status == 1u || status == 3u ? 1.0f : 0.0f);
        } else {
            out->shadow_map_tracing_size[i] = out->shadow_map_size[i];
            out->shadow_map_tracing_scale_offset[i] = ages_sky_epic_f4(1.0f, 1.0f, 0.0f, 0.0f);
        }

        if (!light) {
            identity(out->shadow_map_cr_to_light_clip[i].m);
            identity(out->shadow_map_light_clip_to_cr[i].m);
            out->shadow_map_light_dir[i] = ages_sky_epic_f4(space->up.x, space->up.y, space->up.z, 0.0f); /* AGES-AXIS-OK: space->up */
            out->shadow_map_params[i] = ages_sky_epic_f4(1.0f, 1.0f, 0.0f, 0.0f);
            continue;
        }

        float light_pos[3], anchor_cr[3], far_km;
        ages_sky_epic_cloud_shadow_matrices(s, c, light, q, space, in->camera_position, resolution,
                                            out->shadow_map_cr_to_light_clip[i].m,
                                            out->shadow_map_light_clip_to_cr[i].m, light_pos, anchor_cr, &far_km);
        out->shadow_map_light_pos[i] = ages_sky_epic_f4(light_pos[0], light_pos[1], light_pos[2],
                                                        cosf(q->cloud_shadow_temporal_cut_history_rad));
        out->shadow_map_anchor_pos[i] = ages_sky_epic_f4(anchor_cr[0], anchor_cr[1], anchor_cr[2], 0.0f);
        const ages_vec3 d = light->direction_to_light;
        out->shadow_map_light_dir[i] = ages_sky_epic_f4(-d.x, -d.y, -d.z, temporal_weight); /* AGES-AXIS-OK: vec3 negate */

        /* More samples with the light near the horizon. */
        double anchor[3], normal[3], travel[3];
        ground_anchor_km(camera, center, radius, anchor, normal);
        travel_direction_ue(space, light, travel);
        float count = fminf(AGES_SKY_CLOUD_SHADOW_BASE_SAMPLES * light->cloud_shadow_ray_sample_count_scale,
                            q->cloud_shadow_map_ray_sample_max_count);
        count = at_least(count, 4.0f);
        const float horizon_extra = at_least(q->cloud_shadow_map_ray_sample_horizon_multiplier - 1.0f, 0.0f);
        const double cos_sun = fabs(dot_d(normal, travel));
        const float horizon = cos_sun > 0.2 ? (float)(0.2 / cos_sun) : 1.0f;
        out->shadow_map_params[i] = ages_sky_epic_f4(far_km, light->cloud_shadow_strength, light->cloud_shadow_depth_bias,
                                                     count + horizon_extra * count * horizon);
    }

    /* Sky ambient occlusion. */
    uint32_t ao = (uint32_t)AGES_SKY_CLOUD_SHADOW_BASE_RESOLUTION;
    if (ao > q->cloud_sky_ao_max_resolution) ao = q->cloud_sky_ao_max_resolution;
    if (!ao) ao = 1u;
    sizes->cloud_sky_ao = ao;
    out->sky_ao_size = size_f4(ao, ao);
    sky_ao_matrices(s, c, q, space, in->camera_position, out);
    out->sky_ao.y = AGES_SKY_CLOUD_AO_STRENGTH;
    out->sky_ao.z = (float)q->cloud_sky_ao_trace_sample_count; /* AGES-AXIS-OK: packed sample count */

    /* Render targets: only perspective main views reconstruct over time. */
    const int temporal = !reflection && !(in->clip_flags & AGES_SKY_CLIP_ORTHOGRAPHIC);
    const uint32_t mode = temporal ? vrt->mode : 3u; /* 3: full resolution trace, no reconstruction */
    const uint32_t trace = temporal ? vrt->trace_downsample : 1u;
    const uint32_t reconstruct = temporal ? vrt->reconstruct_downsample : 1u;
    const uint32_t upsampling = mode == 2u || mode == 3u ? 2u : ages_sky_epic_clampu(q->cloud_upsampling_mode, 0u, 4u);

    out->render.x = mode;
    out->render.y = upsampling;
    /* AGES: where the history accumulates (modes 0 and 2) the whole 64-step noise index is used, not the index
     * modulo the dither pattern, so a pixel's step offset differs on each visit and the history averages the noise
     * out (the shader rotates the blue noise by it). Modes 1 and 3 keep no history: each pixel would show a new
     * offset every frame as sparkle, so they keep the original, steady pattern (the index modulo the pattern). */
    const int accumulates = temporal && (mode == 0u || mode == 2u);
    out->render.z = accumulates ? vrt->noise_frame_index /* AGES-AXIS-OK: render.z packs the noise index */
                                : temporal ? vrt->noise_frame_index % (trace * trace)
                                           : in->frame_index % 8u;
    out->render.w = temporal ? vrt->history_valid : 0u;
    out->tracing_pixel.x = temporal ? vrt->current_pixel_offset[0] : 0u;
    out->tracing_pixel.y = temporal ? vrt->current_pixel_offset[1] : 0u;
    out->tracing_pixel.z = trace; /* AGES-AXIS-OK: downsample factor */
    out->tracing_pixel.w = reconstruct;

    const uint32_t full_w = divide_up(in->buffer_width, reconstruct);
    const uint32_t full_h = divide_up(in->buffer_height, reconstruct);
    const uint32_t view_w = divide_up(in->viewport_width, reconstruct);
    const uint32_t view_h = divide_up(in->viewport_height, reconstruct);
    sizes->cloud_reconstruct[0] = full_w;
    sizes->cloud_reconstruct[1] = full_h;
    sizes->cloud_trace[0] = divide_up(full_w, trace);
    sizes->cloud_trace[1] = divide_up(full_h, trace);
    out->trace_size = size_f4(divide_up(view_w, trace), divide_up(view_h, trace));
    out->reconstruct_size = size_f4(view_w, view_h);
    const float scale_x = (float)view_w / (float)full_w;
    const float scale_y = (float)view_h / (float)full_h;
    /* Half a texel in from the edge of the view rect. */
    out->reconstruct_uv = ages_sky_epic_f4(scale_x, scale_y, scale_x * (((float)view_w - 0.51f) / (float)view_w),
                                           scale_y * (((float)view_h - 0.51f) / (float)view_h));
    out->reprojection = ages_sky_epic_f4(at_least(q->cloud_uv_noise_sample_acceptance_weight, 0.0f),
                                         at_least(q->cloud_min_distance_km_to_enable_reprojection, 0.0f),
                                         at_least(q->cloud_min_distance_km_to_disable_disocclusion, 0.0f), 1.0f);
    out->ap_fade = ages_sky_epic_f4(c->ap_rayleigh_start_distance_km,
                                    1.0f / at_least(c->ap_rayleigh_fade_distance_km, 0.00001f), /* AGES-AXIS-OK: 1 cm minimum in km */
                                    c->ap_mie_start_distance_km,
                                    1.0f / at_least(c->ap_mie_fade_distance_km, 0.00001f)); /* AGES-AXIS-OK: 1 cm minimum in km */
    out->features.x = q->cloud_flags;
    out->features.y = c->flags;
    out->features.z = (uint32_t)ages_sky_epic_clampf(q->cloud_local_lights_shadow_sample_count, 0.0f, 128.0f); /* AGES-AXIS-OK: packed count */
}
