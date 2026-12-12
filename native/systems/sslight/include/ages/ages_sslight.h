/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_sslight.h - screen-space lighting: ground-truth ambient occlusion (GTAO),
 * screen-space reflections (SSR), screen-space shadows (contact shadows) and
 * screen-space subsurface scattering (SSS). Public C API of the "sslight" system
 * library (docs/systems/sslight/DESIGN.md).
 *
 * The library is the CPU half only: validated settings, per-view temporal state,
 * sample rotation tables, render-target sizes, depth reconstruction constants,
 * shadow dispatch lists, subsurface kernels and the profile table. It owns no GPU
 * resource. Every frame it fills one POD constant block
 * (ages_sslight_gpu_constants) that the engine uploads as it is; the HLSL reads
 * the same layout through a header generated from this file
 * (scripts/gen_sslight_hlsl.py).
 *
 * Conventions (ARCHITECTURE section 2):
 *   - World positions and directions are in the host's space and units.
 *     "Camera-relative" (cr) = world position minus the camera position.
 *   - VIEW SPACE is this library's own, whatever the host uses: x right, y up,
 *     z forward (view depth is +z), left-handed, host length units. The host
 *     passes camera_relative_to_view into it.
 *   - Matrices are float[16], column-major, column vectors (p' = M p).
 *   - Lengths carry their unit in the name: _m (metres, scaled by
 *     space->meters_per_unit), _cm (subsurface profiles, as in UE, so values
 *     carry over). "screen" lengths are a fraction of the viewport.
 *   - Colours are linear Rec.709.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls;
 *   ANY   pure function of its arguments.
 * There are no RANGE entry points.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_SSLIGHT_H
#define AGES_SSLIGHT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_SSLIGHT_API_MAJOR 1u
#define AGES_SSLIGHT_API_MINOR 0u
#define AGES_SSLIGHT_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_SSLIGHT_MAX_VIEWS 64u              /* "max_views" */
#define AGES_SSLIGHT_MAX_PROFILES 255u          /* "max_profiles"; shader index 1..255, 0 = none */
#define AGES_SSLIGHT_MAX_SHADOW_LIGHTS 4u       /* "max_shadow_lights" */
#define AGES_SSLIGHT_MAX_SHADOW_DISPATCHES 8u
#define AGES_SSLIGHT_BEND_WAVE_SIZE 64u
#define AGES_SSLIGHT_BEND_SAMPLE_COUNT 60u
#define AGES_SSLIGHT_MAX_HZB_MIPS 14u
/* desc->query("gpu_layout") answers sizeof(ages_sslight_gpu_constants). */

/* Subsurface profile table: one row per profile index, float4 texels. The layout
 * is the ported shaders' (SubsurfaceProfileCommon.ush). */
#define AGES_SSLIGHT_ROW_TINT_SCALE 0u
#define AGES_SSLIGHT_ROW_SURFACE_ALBEDO 1u
#define AGES_SSLIGHT_ROW_MEAN_FREE_PATH 2u
#define AGES_SSLIGHT_ROW_TRANSMISSION 3u
#define AGES_SSLIGHT_ROW_BOUNDARY_BLEED 4u
#define AGES_SSLIGHT_ROW_DUAL_SPECULAR 5u
#define AGES_SSLIGHT_ROW_KERNEL0 6u             /* 13 samples */
#define AGES_SSLIGHT_ROW_KERNEL1 19u            /* 9 samples */
#define AGES_SSLIGHT_ROW_KERNEL2 28u            /* 6 samples */
#define AGES_SSLIGHT_ROW_TRANSMISSION_PROFILE 34u /* 32 samples */
#define AGES_SSLIGHT_PROFILE_ROW_TEXELS 66u

AGES_DEFINE_HANDLE(ages_sslight_view);
AGES_DEFINE_HANDLE(ages_sslight_profile);

/* default_settings presets. */
#define AGES_SSLIGHT_PRESET_LOW 0
#define AGES_SSLIGHT_PRESET_MEDIUM 1
#define AGES_SSLIGHT_PRESET_HIGH 2   /* UE 5.9 defaults */
#define AGES_SSLIGHT_PRESET_ULTRA 3

/* ages_sslight_settings.effects */
#define AGES_SSLIGHT_EFFECT_AO      (1u << 0)
#define AGES_SSLIGHT_EFFECT_SHADOWS (1u << 1)
#define AGES_SSLIGHT_EFFECT_SSR     (1u << 2)
#define AGES_SSLIGHT_EFFECT_SSS     (1u << 3)

/* ages_sslight_settings.ao_flags */
#define AGES_SSLIGHT_AO_SPATIAL        (1u << 0)
#define AGES_SSLIGHT_AO_TEMPORAL       (1u << 1)
#define AGES_SSLIGHT_AO_DEPTH_UPSAMPLE (1u << 2)
#define AGES_SSLIGHT_AO_USE_NORMALS    (1u << 3) /* else normals from depth */
#define AGES_SSLIGHT_AO_HALF_RES       (1u << 4)

/* ages_sslight_settings.shadow_intensity_mode (UE also has a per-primitive flag
 * mode, which needs a stencil bit this port does not have). */
#define AGES_SSLIGHT_SHADOW_INTENSITY_BY_DEPTH 1
#define AGES_SSLIGHT_SHADOW_INTENSITY_FORCE_CASTING 2

/* ages_sslight_settings.shadow_flags */
#define AGES_SSLIGHT_SHADOW_BEND           (1u << 0) /* compute technique for directional lights */
#define AGES_SSLIGHT_SHADOW_LENGTH_IN_WORLD (1u << 1) /* lengths are metres, else screen */

/* ages_sslight_settings.ssr_flags */
#define AGES_SSLIGHT_SSR_TEMPORAL (1u << 0)
#define AGES_SSLIGHT_SSR_HALF_RES (1u << 1)

/* ages_sslight_settings.sss_flags */
#define AGES_SSLIGHT_SSS_HALF_RES     (1u << 0)
#define AGES_SSLIGHT_SSS_BURLEY       (1u << 1) /* M5: SssBurleyCS (reduced) in place of the separable passes */
#define AGES_SSLIGHT_SSS_TRANSMISSION (1u << 2)

/* Settings of one view. Extensible; set_settings copies, validates and clamps. */
typedef struct ages_sslight_settings {
    uint32_t size; uint32_t version;     /* AGES_SSLIGHT_SETTINGS_VERSION */
    uint32_t effects;                    /* AGES_SSLIGHT_EFFECT_* */
    int32_t  debug_view;                 /* 0 = off; values are the shaders' */

    /* GTAO. UE post-process AmbientOcclusion* and r.GTAO.*, cm divided by 100. */
    float    ao_intensity;               /* 0..1 */
    float    ao_radius_m;                /* 2.0 */
    float    ao_power;                   /* 2.0 */
    float    ao_bias_m;                  /* 0.03 */
    float    ao_quality;                 /* 0..100, 50 */
    float    ao_fade_distance_m;         /* 80 */
    float    ao_fade_radius_m;           /* 50 */
    float    ao_temporal_weight;         /* weight of the new frame, 0.01..1, 0.1 */
    float    ao_thickness_blend;         /* 0..1, 0.5 */
    float    ao_falloff_end_m;           /* 2.0 */
    float    ao_falloff_start_ratio;     /* 0..0.999, 0.5 */
    int32_t  ao_num_angles;              /* 1..16, 2 */
    int32_t  ao_tap_level;               /* 0..4 -> 4, 6, 8, 12, 20 taps per direction */
    int32_t  ao_filter_width;            /* 4 or 5, 5 */
    uint32_t ao_flags;                   /* AGES_SSLIGHT_AO_* */

    /* Screen-space shadows. */
    float    shadow_length;              /* screen fraction, or metres with LENGTH_IN_WORLD */
    float    shadow_casting_intensity;   /* 0..1, 1 */
    float    shadow_non_casting_intensity; /* 0..1, 0 */
    float    shadow_surface_thickness;   /* Bend, relative depth, 0.005 */
    float    shadow_bilinear_threshold;  /* Bend */
    float    shadow_contrast;            /* Bend, >= 1 */
    float    shadow_fade_start_m;        /* 16 */
    float    shadow_fade_length_m;       /* 8 */
    int32_t  shadow_intensity_mode;      /* AGES_SSLIGHT_SHADOW_INTENSITY_* */
    int32_t  shadow_ray_steps;           /* ray march, 1..64, 8 */
    uint32_t shadow_flags;               /* AGES_SSLIGHT_SHADOW_* */

    /* SSR. */
    int32_t  ssr_quality;                /* 1..4: UE low..epic (steps/rays 8/1, 16/1, 8/4, 12/12) */
    float    ssr_intensity;              /* 0..1, 1 */
    float    ssr_max_roughness;          /* 0.01..1, 0.6 */
    float    ssr_temporal_weight;        /* weight of the new frame, 0.01..1 */
    uint32_t ssr_flags;                  /* AGES_SSLIGHT_SSR_* */

    /* SSS. */
    float    sss_scale;                  /* UE r.SSS.Scale, 1 */
    int32_t  sss_kernel;                 /* 0 = 13 samples, 1 = 9, 2 = 6 */
    uint32_t sss_flags;                  /* AGES_SSLIGHT_SSS_* */
} ages_sslight_settings;
#define AGES_SSLIGHT_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_settings, 152);

/* ages_sslight_profile_desc.flags */
#define AGES_SSLIGHT_PROFILE_BURLEY         (1u << 0)
#define AGES_SSLIGHT_PROFILE_MEAN_FREE_PATH (1u << 1) /* use albedo + mean free path, not the colours */

/* One subsurface profile (UE FSubsurfaceProfileStruct). */
typedef struct ages_sslight_profile_desc {
    uint32_t  size; uint32_t version;    /* AGES_SSLIGHT_PROFILE_VERSION */
    ages_vec3 surface_albedo;
    ages_vec3 mean_free_path_color;
    float     mean_free_path_distance_cm;
    float     world_unit_scale;          /* 0.1 */
    float     scatter_radius_cm;         /* 1.2 */
    ages_vec3 tint;
    ages_vec3 subsurface_color;
    ages_vec3 falloff_color;
    ages_vec3 boundary_color_bleed;
    ages_vec3 transmission_tint;
    float     extinction_scale;          /* 1 */
    float     normal_scale;              /* 0.08 */
    float     scattering_distribution;   /* 0.93 */
    float     ior;                       /* 1.55 */
    float     roughness0;                /* 0.75 */
    float     roughness1;                /* 1.30 */
    float     lobe_mix;                  /* 0.85 */
    uint32_t  flags;                     /* AGES_SSLIGHT_PROFILE_* */
} ages_sslight_profile_desc;
#define AGES_SSLIGHT_PROFILE_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_profile_desc, 136);

typedef struct ages_sslight_view_desc {
    uint32_t size; uint32_t version;     /* AGES_SSLIGHT_VIEW_DESC_VERSION */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
    uint64_t user;
} ages_sslight_view_desc;
#define AGES_SSLIGHT_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_view_desc, 24);

/* ages_sslight_view_info.history_flags */
#define AGES_SSLIGHT_HISTORY_AO    (1u << 0)
#define AGES_SSLIGHT_HISTORY_COLOR (1u << 1)
#define AGES_SSLIGHT_HISTORY_SSR   (1u << 2)

typedef struct ages_sslight_view_info {
    uint32_t size; uint32_t version;     /* AGES_SSLIGHT_VIEW_INFO_VERSION; the caller sets both */
    uint32_t frame_count;
    uint32_t history_flags;              /* AGES_SSLIGHT_HISTORY_* that are valid */
    uint64_t user;
} ages_sslight_view_info;
#define AGES_SSLIGHT_VIEW_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_view_info, 24);

/* ---- frame ------------------------------------------------------------------ */

/* ages_sslight_frame_input.clip_flags: the host GPU's clip-space conventions. */
#define AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE (1u << 0)
#define AGES_SSLIGHT_CLIP_REVERSED_Z        (1u << 1)
#define AGES_SSLIGHT_CLIP_UV_Y_DOWN         (1u << 2)
#define AGES_SSLIGHT_CLIP_ORTHOGRAPHIC      (1u << 3)

/* ages_sslight_frame_input.flags */
#define AGES_SSLIGHT_FRAME_CAMERA_CUT (1u << 0) /* drop every temporal history */

/* ages_sslight_shadow_light.kind */
#define AGES_SSLIGHT_LIGHT_DIRECTIONAL 0
#define AGES_SSLIGHT_LIGHT_POSITIONAL 1

typedef struct ages_sslight_shadow_light {
    int32_t   kind;                      /* AGES_SSLIGHT_LIGHT_* */
    uint32_t  flags;                     /* reserved, 0 */
    ages_vec3 vector;                    /* directional: unit, toward the light; positional: cr position */
    float     length;                    /* 0 = settings.shadow_length */
    float     intensity;                 /* multiplies the casting intensities, 0..1 */
    float     _pad0;
} ages_sslight_shadow_light;
AGES_ASSERT_SIZE(ages_sslight_shadow_light, 32);

typedef struct ages_sslight_frame_input {
    uint32_t size; uint32_t version;     /* AGES_SSLIGHT_FRAME_INPUT_VERSION */
    double   camera_position[3];         /* host world position, host units */
    float    camera_relative_to_view[16];
    float    view_to_clip[16];           /* host GPU convention, WITHOUT temporal jitter */
    ages_vec3 jitter_pixels;             /* x, y; added to NDC as 2 * jitter / viewport. z unused */
    uint32_t clip_flags;                 /* AGES_SSLIGHT_CLIP_* */
    uint32_t viewport_width;
    uint32_t viewport_height;
    uint32_t buffer_width;               /* >= viewport */
    uint32_t buffer_height;
    uint32_t frame_index;                /* monotonic */
    uint32_t flags;                      /* AGES_SSLIGHT_FRAME_* */
    float    delta_time;
    float    pre_exposure;               /* > 0 */
    uint32_t light_count;                /* <= AGES_SSLIGHT_MAX_SHADOW_LIGHTS */
    uint32_t _pad0;
    ages_sslight_shadow_light lights[4];
} ages_sslight_frame_input;
#define AGES_SSLIGHT_FRAME_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_frame_input, 344);

/* ages_sslight_frame_output.dirty */
#define AGES_SSLIGHT_DIRTY_RESOURCES     (1u << 0) /* a size changed: reallocate */
#define AGES_SSLIGHT_DIRTY_AO_HISTORY    (1u << 1) /* history is invalid this frame */
#define AGES_SSLIGHT_DIRTY_SSR_HISTORY   (1u << 2)
#define AGES_SSLIGHT_DIRTY_COLOR_HISTORY (1u << 3)
#define AGES_SSLIGHT_DIRTY_PROFILES      (1u << 4) /* re-upload the profile table */

/* ages_sslight_frame_output.passes */
#define AGES_SSLIGHT_PASS_HZB            (1u << 0)
#define AGES_SSLIGHT_PASS_AO             (1u << 1)
#define AGES_SSLIGHT_PASS_AO_SPATIAL     (1u << 2) /* with every AO pass: also applies power and intensity */
#define AGES_SSLIGHT_PASS_AO_TEMPORAL    (1u << 3)
#define AGES_SSLIGHT_PASS_AO_UPSAMPLE    (1u << 4)
#define AGES_SSLIGHT_PASS_SHADOW_BEND    (1u << 5)
#define AGES_SSLIGHT_PASS_SHADOW_MARCH   (1u << 6)
#define AGES_SSLIGHT_PASS_SSR            (1u << 7)
#define AGES_SSLIGHT_PASS_SSR_TEMPORAL   (1u << 8)
#define AGES_SSLIGHT_PASS_SSS            (1u << 9)
#define AGES_SSLIGHT_PASS_COLOR_HISTORY  (1u << 10) /* keep this frame's opaque colour */

typedef struct ages_sslight_resource_sizes {
    uint32_t hzb_width, hzb_height, hzb_mips;
    uint32_t ao_width, ao_height;
    uint32_t shadow_width, shadow_height;
    uint32_t ssr_width, ssr_height;
    uint32_t ssr_tiles_x, ssr_tiles_y;
    uint32_t sss_width, sss_height;
    uint32_t profile_rows;               /* highest profile index in use + 1 */
} ages_sslight_resource_sizes;
AGES_ASSERT_SIZE(ages_sslight_resource_sizes, 56);

/* One compute dispatch of the Bend technique. */
typedef struct ages_sslight_dispatch {
    int32_t wave_count[3];               /* Dispatch(x, y, z) */
    int32_t wave_offset[2];              /* shader parameter */
} ages_sslight_dispatch;
AGES_ASSERT_SIZE(ages_sslight_dispatch, 20);

/* ages_sslight_light_shadow.technique */
#define AGES_SSLIGHT_TECHNIQUE_NONE 0u
#define AGES_SSLIGHT_TECHNIQUE_BEND 1u
#define AGES_SSLIGHT_TECHNIQUE_MARCH 2u

typedef struct ages_sslight_light_shadow {
    float    light_coordinate[4];        /* Bend shader parameter */
    uint32_t technique;                  /* AGES_SSLIGHT_TECHNIQUE_* */
    uint32_t dispatch_count;             /* BEND only */
    ages_sslight_dispatch dispatches[8];
} ages_sslight_light_shadow;
AGES_ASSERT_SIZE(ages_sslight_light_shadow, 184);

typedef struct ages_sslight_frame_output {
    uint32_t size; uint32_t version;     /* AGES_SSLIGHT_FRAME_OUTPUT_VERSION; the caller sets both */
    uint32_t dirty;                      /* AGES_SSLIGHT_DIRTY_* */
    uint32_t passes;                     /* AGES_SSLIGHT_PASS_* */
    ages_sslight_resource_sizes sizes;
    uint32_t history_index;              /* 0 or 1: which history texture is written */
    uint32_t profile_version;
    uint32_t shadow_light_count;
    uint32_t _pad0;
    ages_sslight_light_shadow shadows[4];
} ages_sslight_frame_output;
#define AGES_SSLIGHT_FRAME_OUTPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_sslight_frame_output, 824);

/* ---- GPU constant block ----------------------------------------------------- *
 * Shared byte for byte with HLSL. Structs named ages_sslight_gpu_* hold only
 * ages_sslight_f4 / _u4 / _m4 fields or arrays of them, so every field starts on a
 * 16-byte boundary. "world" = host units. */
typedef struct ages_sslight_f4 { float x, y, z, w; } ages_sslight_f4;
typedef struct ages_sslight_u4 { uint32_t x, y, z, w; } ages_sslight_u4;
typedef struct ages_sslight_m4 { float m[16]; } ages_sslight_m4;
AGES_ASSERT_SIZE(ages_sslight_f4, 16);
AGES_ASSERT_SIZE(ages_sslight_u4, 16);
AGES_ASSERT_SIZE(ages_sslight_m4, 64);

typedef struct ages_sslight_gpu_view {
    ages_sslight_m4 cr_to_view;
    ages_sslight_m4 view_to_clip;        /* jittered, as rasterised */
    ages_sslight_m4 clip_to_view;
    ages_sslight_m4 view_to_cr;
    ages_sslight_m4 clip_to_prev_clip;   /* unjittered, current to previous frame */
    ages_sslight_f4 viewport;            /* w, h, 1/w, 1/h */
    ages_sslight_f4 buffer;              /* w, h, 1/w, 1/h */
    ages_sslight_f4 depth;               /* perspective: view_z = 1/(d*x + y); ortho: d*x + y.
                                          * z 1 if orthographic, w device depth of the far plane */
    ages_sslight_f4 unproject;           /* view.xy = (ndc.xy * xy + zw) * (ortho ? 1 : view_z) */
    ages_sslight_f4 jitter;              /* xy this frame, zw previous (pixels) */
    ages_sslight_f4 scales;              /* x pre_exposure, y 1/pre_exposure, z previous
                                          * pre_exposure, w metres_to_world */
    ages_sslight_u4 frame;               /* x index, y index mod 8, z clip_flags, w passes */
} ages_sslight_gpu_view;
AGES_ASSERT_SIZE(ages_sslight_gpu_view, 432);

typedef struct ages_sslight_gpu_hzb {
    ages_sslight_f4 scale;               /* xy viewport uv -> hzb uv, zw 1/(hzb width, height) */
    ages_sslight_u4 info;                /* x width, y height, z mips, w 0 */
} ages_sslight_gpu_hzb;
AGES_ASSERT_SIZE(ages_sslight_gpu_hzb, 32);

typedef struct ages_sslight_gpu_ao {
    ages_sslight_f4 gtao[5];             /* UE GTAOParams[0..4] */
    ages_sslight_f4 params;              /* x intensity, y power, z bias (world), w radius (world) */
    ages_sslight_f4 fade;                /* x multiplier, y add, z temporal weight, w fov scale */
    ages_sslight_u4 info;                /* x ao_flags, y taps, z filter width, w downsample */
} ages_sslight_gpu_ao;
AGES_ASSERT_SIZE(ages_sslight_gpu_ao, 128);

typedef struct ages_sslight_gpu_shadow {
    ages_sslight_f4 params;              /* x thickness, y bilinear threshold, z contrast, w steps */
    ages_sslight_f4 intensity;           /* x casting, y non casting, z fade start (world),
                                          * w 1/fade length */
    ages_sslight_f4 lights[4];           /* xyz view-space direction (directional) or position,
                                          * w ray length; negative w = positional */
    ages_sslight_u4 info;                /* x light count, y intensity mode, z shadow_flags, w 0 */
} ages_sslight_gpu_shadow;
AGES_ASSERT_SIZE(ages_sslight_gpu_shadow, 112);

typedef struct ages_sslight_gpu_ssr {
    ages_sslight_f4 params;              /* x intensity, y roughness mask scale, z frame random,
                                          * w temporal weight */
    ages_sslight_u4 info;                /* x quality, y steps, z rays, w ssr_flags */
} ages_sslight_gpu_ssr;
AGES_ASSERT_SIZE(ages_sslight_gpu_ssr, 32);

typedef struct ages_sslight_gpu_sss {
    ages_sslight_f4 params;              /* x scale, y pixels per world unit at view depth 1,
                                          * z world units per cm, w 0 */
    ages_sslight_u4 info;                /* x kernel row offset, y kernel size, z sss_flags,
                                          * w profile rows */
} ages_sslight_gpu_sss;
AGES_ASSERT_SIZE(ages_sslight_gpu_sss, 32);

typedef struct ages_sslight_gpu_constants {
    ages_sslight_gpu_view view;
    ages_sslight_gpu_hzb hzb;
    ages_sslight_gpu_ao ao;
    ages_sslight_gpu_shadow shadow;
    ages_sslight_gpu_ssr ssr;
    ages_sslight_gpu_sss sss;
} ages_sslight_gpu_constants;
AGES_ASSERT_SIZE(ages_sslight_gpu_constants, 768);

/* ---- function table ----------------------------------------------------------- */
typedef struct ages_sslight_api {
    uint32_t size; uint32_t version;     /* sizeof(ages_sslight_api), AGES_SSLIGHT_API_MINOR */

    /* ANY: fill `out`; the caller sets size and version. */
    ages_result (AGES_CALL *default_settings)(ages_plugin_ctx* ctx, int32_t preset, ages_sslight_settings* out);
    ages_result (AGES_CALL *default_profile)(ages_plugin_ctx* ctx, ages_sslight_profile_desc* out);

    /* MAIN. A new view has the HIGH preset with effects = AGES_SSLIGHT_EFFECT_AO. */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, const ages_sslight_view_desc* desc, ages_sslight_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_sslight_view view);
    /* READ */
    ages_result (AGES_CALL *view_info)(ages_plugin_ctx* ctx, ages_sslight_view view, ages_sslight_view_info* out_info);
    /* MAIN */
    ages_result (AGES_CALL *set_settings)(ages_plugin_ctx* ctx, ages_sslight_view view, const ages_sslight_settings* settings);
    /* READ: the clamped copy. */
    ages_result (AGES_CALL *get_settings)(ages_plugin_ctx* ctx, ages_sslight_view view, ages_sslight_settings* out);

    /* MAIN. AGES_ERR_STATE when all AGES_SSLIGHT_MAX_PROFILES indices are used. */
    ages_result (AGES_CALL *profile_create)(ages_plugin_ctx* ctx, const ages_sslight_profile_desc* desc, ages_sslight_profile* out_profile);
    ages_result (AGES_CALL *profile_update)(ages_plugin_ctx* ctx, ages_sslight_profile profile, const ages_sslight_profile_desc* desc);
    ages_result (AGES_CALL *profile_destroy)(ages_plugin_ctx* ctx, ages_sslight_profile profile);
    /* READ: the table row (1..255) materials write; stable for the profile's life. */
    ages_result (AGES_CALL *profile_index)(ages_plugin_ctx* ctx, ages_sslight_profile profile, uint32_t* out_index);
    /* READ: write sizes.profile_rows rows of AGES_SSLIGHT_PROFILE_ROW_TEXELS float4
     * texels (row 0 is zero). AGES_ERR_BUFFER_TOO_SMALL sets out_rows. */
    ages_result (AGES_CALL *profile_table)(ages_plugin_ctx* ctx, float* out_texels, uint64_t float_capacity, uint32_t* out_rows);

    /* MAIN: once per view per rendered frame. Both outputs are written in full. */
    ages_result (AGES_CALL *build_frame)(ages_plugin_ctx* ctx, ages_sslight_view view, const ages_sslight_frame_input* input,
                                         ages_sslight_frame_output* out_frame, ages_sslight_gpu_constants* out_constants);
} ages_sslight_api;
AGES_ASSERT_SIZE(ages_sslight_api, 112);

AGES_END_C

#endif /* AGES_SSLIGHT_H */
