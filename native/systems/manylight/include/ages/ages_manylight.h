/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_manylight.h - many shadowed lights by stochastic sampling. Public C API of
 * the "manylight" system library (docs/systems/manylight/DESIGN.md).
 *
 * The library is the CPU half only: the light set, the per-view GPU light
 * records, the previous-frame light mapping that history guiding needs, buffer
 * sizes and one GPU constant block. It owns no GPU resource. Sampling, per-cell
 * light lists, ray tracing, shading and denoising are HLSL in the engine package.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions, directions and lengths are in the host's space and units, except
 *     fields ending in _m (metres), which the library scales by
 *     space->meters_per_unit.
 *   - Colours are linear Rec.709. Angles are radians.
 *   - The only matrices are float[16], column-major, column vectors (p' = M p),
 *     in the host GPU's clip convention (AGES_MANYLIGHT_CLIP_*).
 *   - "cr" = camera-relative: world position minus the camera position.
 *
 * Threading (ARCHITECTURE section 4): MAIN never concurrent with any other call
 * into this system; READ concurrent with READ; ANY pure.
 */
#ifndef AGES_MANYLIGHT_H
#define AGES_MANYLIGHT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_MANYLIGHT_API_MAJOR 1u
#define AGES_MANYLIGHT_API_MINOR 0u
#define AGES_MANYLIGHT_STATE_SCHEMA 1u

/* Limits (also desc->query "max_scenes", "max_views", "max_lights", "max_view_lights"). */
#define AGES_MANYLIGHT_MAX_SCENES 4u
#define AGES_MANYLIGHT_MAX_VIEWS 16u         /* per scene */
#define AGES_MANYLIGHT_MAX_LIGHTS 65536u     /* per scene */
#define AGES_MANYLIGHT_MAX_VIEW_LIGHTS 32767u /* a packed sample holds 15 bits; 0x7FFF = none */
#define AGES_MANYLIGHT_MAX_LIGHTS_PER_CELL 256u
#define AGES_MANYLIGHT_NO_INDEX 0xFFFFFFFFu  /* previous-frame index of a new light */

/* Screen tiles of the light-history hash, and the words kept per tile. */
#define AGES_MANYLIGHT_HASH_TILE_SIZE 8u
#define AGES_MANYLIGHT_VISIBLE_HASH_WORDS 4u
#define AGES_MANYLIGHT_HIDDEN_HASH_WORDS 2u

AGES_DEFINE_HANDLE(ages_manylight_scene);
AGES_DEFINE_HANDLE(ages_manylight_view);
AGES_DEFINE_HANDLE(ages_manylight_light);

/* ---- quality -------------------------------------------------------------- */

#define AGES_MANYLIGHT_PRESET_DEFAULT 0 /* the ported source defaults */
#define AGES_MANYLIGHT_PRESET_LOW     1
#define AGES_MANYLIGHT_PRESET_HIGH    2

#define AGES_MANYLIGHT_FEATURE_GUIDE_BY_HISTORY (1u << 0)
#define AGES_MANYLIGHT_FEATURE_TEMPORAL         (1u << 1)
#define AGES_MANYLIGHT_FEATURE_SPATIAL          (1u << 2)
#define AGES_MANYLIGHT_FEATURE_SCREEN_TRACES    (1u << 3)
#define AGES_MANYLIGHT_FEATURE_HARDWARE_RAYS    (1u << 4)
#define AGES_MANYLIGHT_FEATURE_SOFT_SHADOWS     (1u << 5)

typedef struct ages_manylight_quality {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    uint32_t downsample_mode;            /* 0 full, 1 checkerboard (2x1), 2 half (2x2) */
    uint32_t samples_per_pixel;          /* 1, 2 or 4 per downsampled pixel */
    uint32_t features;                   /* AGES_MANYLIGHT_FEATURE_* */
    uint32_t max_lights_per_cell;
    uint32_t grid_pixel_size;            /* screen pixels per cell side */
    uint32_t grid_slices;                /* depth slices; 1 = screen tiles */
    float    min_sample_weight;          /* pre-exposed luminance under which a light fades out */
    float    max_shading_weight;
    float    max_shading_weight_hidden;
    float    hidden_pdf_weight;          /* weight factor for lights hidden last frame */
    float    hidden_pdf_weight_history_miss;
    uint32_t temporal_min_frames_history_miss;
    uint32_t temporal_max_frames;
    float    neighborhood_clamp_scale;
    float    history_distance_threshold;
    float    spatial_depth_weight_scale;
    float    spatial_kernel_radius;      /* pixels */
    uint32_t spatial_num_samples;
    uint32_t spatial_max_disocclusion_frames;
    float    spatial_disocclusion_diffuse_scale;
    float    spatial_disocclusion_specular_scale;
    float    spatial_history_stddev_threshold;
    uint32_t screen_trace_max_iterations;
    float    screen_trace_max_distance_m;
    float    screen_trace_depth_thickness;             /* relative to depth */
    float    screen_trace_depth_thickness_no_fallback; /* used without hardware rays */
    float    screen_trace_normal_bias_m;
    float    grid_max_distance_m;        /* 0 = the camera far plane */
    uint32_t _pad0; uint32_t _pad1;
} ages_manylight_quality;
AGES_ASSERT_SIZE(ages_manylight_quality, 128);

/* ---- lights --------------------------------------------------------------- */

#define AGES_MANYLIGHT_TYPE_POINT 0
#define AGES_MANYLIGHT_TYPE_SPOT  1
#define AGES_MANYLIGHT_TYPE_RECT  2

#define AGES_MANYLIGHT_LIGHT_ENABLED      (1u << 0)
#define AGES_MANYLIGHT_LIGHT_CAST_SHADOW  (1u << 1)

typedef struct ages_manylight_light_desc {
    uint32_t  size; uint32_t version;    /* sizeof, 1 */
    int32_t   type;                      /* AGES_MANYLIGHT_TYPE_* */
    uint32_t  flags;                     /* AGES_MANYLIGHT_LIGHT_* */
    ages_vec3 position;
    float     range;                     /* influence radius */
    ages_vec3 color;
    float     intensity;                 /* candela */
    ages_vec3 direction;                 /* spot axis / rect normal, unit */
    float     spot_inner_angle_rad;      /* half angle */
    ages_vec3 tangent;                   /* rect width axis, unit */
    float     spot_outer_angle_rad;      /* half angle */
    float     source_radius;
    float     source_length;
    float     rect_width;
    float     rect_height;
    float     diffuse_scale;
    float     specular_scale;
    uint32_t  layer_mask;
    uint32_t  _pad0;
} ages_manylight_light_desc;
AGES_ASSERT_SIZE(ages_manylight_light_desc, 112);

/* One light as the shaders read it (StructuredBuffer _AgesMLLights).
 * flags: bits 0..2 type, bit 3 casts shadow,
 * bit 4 has a soft source (radius or length > 0), bits 16..31 layer mask & 0xFFFF.
 * source_radius is stored as at least 0.01 m, which bounds the near-field falloff. */
#define AGES_MANYLIGHT_GPU_TYPE_MASK   7u
#define AGES_MANYLIGHT_GPU_CAST_SHADOW (1u << 3)
#define AGES_MANYLIGHT_GPU_SOFT        (1u << 4)
#define AGES_MANYLIGHT_GPU_LAYER_SHIFT 16u

typedef struct ages_manylight_gpu_light {
    float    position_cr[3]; float inv_range;
    float    color[3];       float source_radius;   /* color = linear colour x intensity / meters_per_unit^2 */
    float    direction[3];   float source_length;
    float    tangent[3];     uint32_t flags;
    float    spot_cos_outer; float spot_scale;      /* spot_scale = 1 / max(cos_inner - cos_outer, 1e-4); 0 for non-spots */
    float    diffuse_scale;  float specular_scale;
} ages_manylight_gpu_light;
AGES_ASSERT_SIZE(ages_manylight_gpu_light, 80);
/* Rect lights keep half width in source_radius and half height in source_length. */

/* ---- constants ------------------------------------------------------------ */

/* Clip convention of the host, bits of frame_input.flags and constants.counts[2]. */
#define AGES_MANYLIGHT_CLIP_DEPTH_ZERO_TO_ONE (1u << 0)
#define AGES_MANYLIGHT_CLIP_REVERSED_Z        (1u << 1)
#define AGES_MANYLIGHT_CLIP_UV_Y_DOWN         (1u << 2)
#define AGES_MANYLIGHT_FRAME_CAMERA_CUT       (1u << 8)  /* drop all history */
#define AGES_MANYLIGHT_FRAME_HISTORY_VALID    (1u << 9)  /* set by the library in counts[2] */
/* constants.counts[2] also carries quality.features << 16. */
#define AGES_MANYLIGHT_FEATURE_SHIFT 16u

/* cbuffer AgesManyLightConstants. Only float4 / uint4 / float4x4, so the C layout
 * is the HLSL cbuffer layout (scripts/gen_manylight_hlsl.py emits the twin). */
typedef struct ages_manylight_gpu_constants {
    float    world_cr_to_clip[16];
    float    clip_to_world_cr[16];
    float    prev_world_cr_to_clip[16];  /* takes positions relative to the CURRENT camera */
    float    camera_forward_near[4];     /* xyz forward, w near plane */
    float    view_size[4];               /* width, height, 1/width, 1/height */
    float    downsampled_size[4];        /* width, height, 1/width, 1/height */
    uint32_t sample_layout[4];           /* downsample x, y; samples per pixel x, y */
    uint32_t grid[4];                    /* cells x, y, z; cell stride in words */
    float    grid_z[4];                  /* pixels per cell, z scale, z bias, max lights per cell */
    uint32_t counts[4];                  /* lights, state frame index, flags, 0 */
    float    sampling[4];                /* min weight, hidden weight, hidden weight on history miss, pre-exposure */
    float    shading[4];                 /* max weight, max weight hidden, previous pre-exposure, 0 */
    float    temporal[4];                /* min frames on miss, max frames, clamp scale, history distance */
    float    spatial[4];                 /* depth weight scale, radius, samples, max disocclusion frames */
    float    spatial2[4];                /* diffuse scale, specular scale, history stddev threshold, 0 */
    float    screen_trace[4];            /* iterations, max distance, thickness, normal bias */
    uint32_t hash[4];                    /* tiles x, y; previous tiles x, y */
} ages_manylight_gpu_constants;
AGES_ASSERT_SIZE(ages_manylight_gpu_constants, 416);

/* ---- scene, view, frame --------------------------------------------------- */

typedef struct ages_manylight_scene_desc {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    uint32_t max_lights;                 /* 0 = AGES_MANYLIGHT_MAX_LIGHTS */
    uint32_t _pad0;
} ages_manylight_scene_desc;
AGES_ASSERT_SIZE(ages_manylight_scene_desc, 16);

typedef struct ages_manylight_scene_info {
    uint32_t size; uint32_t version;
    uint32_t light_count;
    uint32_t view_count;
} ages_manylight_scene_info;
AGES_ASSERT_SIZE(ages_manylight_scene_info, 16);

typedef struct ages_manylight_frame_input {
    uint32_t  size; uint32_t version;    /* sizeof, 1 */
    double    camera_position[3];
    ages_vec3 camera_forward; float near_plane;
    ages_vec3 camera_right;   float tan_half_fov_x; /* bound the frustum for off-centre projections */
    ages_vec3 camera_up;      float tan_half_fov_y;
    float     world_cr_to_clip[16];      /* unjittered */
    uint32_t  view_width; uint32_t view_height;
    uint32_t  flags;                     /* AGES_MANYLIGHT_CLIP_* | AGES_MANYLIGHT_FRAME_CAMERA_CUT */
    uint32_t  _pad0;
    float     pre_exposure;              /* <= 0 means 1 */
    float     delta_time;
    float     far_plane;
    float     _pad1;
} ages_manylight_frame_input;
AGES_ASSERT_SIZE(ages_manylight_frame_input, 176);

#define AGES_MANYLIGHT_DIRTY_RESOURCES (1u << 0) /* a buffer or texture size changed */
#define AGES_MANYLIGHT_DIRTY_HISTORY   (1u << 1) /* clear the denoiser and hash histories */

typedef struct ages_manylight_frame_output {
    uint32_t size; uint32_t version;     /* sizeof, 1 */
    uint32_t dirty;                      /* AGES_MANYLIGHT_DIRTY_* */
    uint32_t light_count;                /* records written */
    uint32_t scene_light_count;
    uint32_t lights_dropped;             /* in view but over a limit or capacity */
    uint32_t state_frame_index;
    uint32_t history_valid;
    uint32_t downsampled_width; uint32_t downsampled_height;
    uint32_t sample_width; uint32_t sample_height;
    uint32_t tiles_x; uint32_t tiles_y;  /* 8x8 tiles of the full view */
    uint32_t grid_x; uint32_t grid_y; uint32_t grid_z; uint32_t cell_stride;
    uint32_t hash_tiles_x; uint32_t hash_tiles_y;
    uint32_t visible_hash_words; uint32_t hidden_hash_words; /* whole buffers */
    uint32_t _pad0; uint32_t _pad1;
} ages_manylight_frame_output;
AGES_ASSERT_SIZE(ages_manylight_frame_output, 96);

/* ---- function table -------------------------------------------------------- */

typedef struct ages_manylight_api {
    uint32_t size; uint32_t version;     /* sizeof, AGES_MANYLIGHT_API_MINOR */

    /* ANY: `out`/size and version are set by the caller. */
    ages_result (AGES_CALL *quality_preset)(ages_plugin_ctx* ctx, int32_t preset, ages_manylight_quality* out);
    ages_result (AGES_CALL *default_light)(ages_plugin_ctx* ctx, int32_t type, ages_manylight_light_desc* out);

    /* MAIN; destroy also destroys the scene's views and lights. */
    ages_result (AGES_CALL *scene_create)(ages_plugin_ctx* ctx, const ages_manylight_scene_desc* desc,
                                          ages_manylight_scene* out_scene);
    ages_result (AGES_CALL *scene_destroy)(ages_plugin_ctx* ctx, ages_manylight_scene scene);
    /* READ */
    ages_result (AGES_CALL *scene_info)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_scene_info* out);
    /* MAIN: copied and clamped. */
    ages_result (AGES_CALL *set_quality)(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                         const ages_manylight_quality* quality);
    /* READ */
    ages_result (AGES_CALL *get_quality)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_quality* out);

    /* MAIN */
    ages_result (AGES_CALL *light_create)(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                          const ages_manylight_light_desc* desc, ages_manylight_light* out_light);
    ages_result (AGES_CALL *light_destroy)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_light light);
    /* MAIN: stale handles and invalid descriptors are skipped; returns the first error. */
    ages_result (AGES_CALL *lights_update)(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                           const ages_manylight_light* lights,
                                           const ages_manylight_light_desc* descs, uint32_t count);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view view);

    /* MAIN, once per view per rendered frame. Culls lights to the frustum, writes
     * the records in ascending handle-slot order (element ages_manylight_gpu_light),
     * and for each record its index in the previous frame of this view (uint32,
     * AGES_MANYLIGHT_NO_INDEX if new) and previous / current light power (float,
     * 1 if new). The three views have the same capacity in elements. */
    ages_result (AGES_CALL *build_frame)(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view view,
                                         const ages_manylight_frame_input* input, ages_manylight_frame_output* out,
                                         ages_manylight_gpu_constants* out_constants, const ages_view* out_lights,
                                         const ages_view* out_prev_index, const ages_view* out_power_ratio);
} ages_manylight_api;
AGES_ASSERT_SIZE(ages_manylight_api, 8 + 13 * 8);

AGES_END_C

#endif /* AGES_MANYLIGHT_H */
