/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_post.h - diaphragm depth of field, histogram auto exposure, local
 * exposure, convolution (FFT) bloom and image-based lens flares. Public C API of
 * the "post" system library (docs/systems/post/DESIGN.md).
 *
 * The library is the CPU half only: setting defaults and clamps, exposure and
 * lens maths, per-view temporal state, resource sizes and one constant block
 * (ages_post_gpu_constants) that the engine uploads as-is. It owns no GPU
 * resource and no texture: kernel images, bokeh LUTs, histograms and histories
 * belong to the engine.
 *
 * Conventions:
 *   - Everything here is screen-space; no world axis is used.
 *   - Lens values keep photographic units (_mm, f-stop, shutter in 1/s, ISO).
 *   - Distances named _m are metres. "units" are host units; the library
 *     converts with space->meters_per_unit.
 *   - Exposure values are EV100. An exposure is the linear factor the shaders
 *     multiply scene colour by.
 *   - Colours are linear Rec.709.
 *   - Settings are passed each frame, already blended: volumes, priorities and
 *     animation curves belong to the host.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls;
 *   ANY   pure function of its arguments.
 * There are no RANGE entry points.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Non-finite floats in any input give AGES_ERR_INVALID_ARG; finite values out
 * of range are clamped.
 */
#ifndef AGES_POST_H
#define AGES_POST_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_POST_API_MAJOR 1u
#define AGES_POST_API_MINOR 0u
#define AGES_POST_STATE_SCHEMA 1u

#define AGES_POST_MAX_VIEWS 64u            /* desc->query("max_views") */
#define AGES_POST_LENS_FLARE_COUNT 8u
#define AGES_POST_HISTOGRAM_BUCKETS 64u
/* desc->query("gpu_layout") answers sizeof(ages_post_gpu_constants); a host
 * refuses a library whose layout differs from its compiled shaders. */

AGES_DEFINE_HANDLE(ages_post_view);

/* ---- settings ------------------------------------------------------------ */

/* ages_post_settings.features and ages_post_quality.feature_mask. */
#define AGES_POST_FEATURE_DEPTH_OF_FIELD    (1u << 0)
#define AGES_POST_FEATURE_EXPOSURE          (1u << 1) /* clear: the library applies no exposure */
#define AGES_POST_FEATURE_LOCAL_EXPOSURE    (1u << 2)
#define AGES_POST_FEATURE_CONVOLUTION_BLOOM (1u << 3)
#define AGES_POST_FEATURE_LENS_FLARES       (1u << 4)

#define AGES_POST_EXPOSURE_HISTOGRAM 0
#define AGES_POST_EXPOSURE_MANUAL    2 /* 1 is reserved */

typedef struct ages_post_exposure_settings {
    int32_t  method;                /* AGES_POST_EXPOSURE_* */
    uint32_t apply_physical_camera; /* 0/1: aperture, shutter and ISO change the exposure */
    float    bias_ev;               /* compensation; +1 is twice as bright */
    float    low_percent;           /* histogram: ignore this share of the darkest pixels, 0..100 */
    float    high_percent;          /* histogram: ignore above this share, 0..100, >= low_percent */
    float    min_ev100;             /* adaptation range; min == max fixes the exposure */
    float    max_ev100;
    float    speed_up;              /* adaptation speed toward brighter scenes, stops per second */
    float    speed_down;
    float    histogram_min_ev100;   /* luminance range of the 64 buckets */
    float    histogram_max_ev100;
    float    shutter_speed;         /* 1/s, e.g. 60 */
    float    iso;
} ages_post_exposure_settings;
AGES_ASSERT_SIZE(ages_post_exposure_settings, 52);

typedef struct ages_post_local_exposure_settings {
    float highlight_contrast;          /* 1 = unchanged; < 1 compresses the base layer above middle grey */
    float shadow_contrast;             /* same below middle grey */
    float highlight_threshold;         /* stops around middle grey left untouched, upper side */
    float shadow_threshold;            /* lower side */
    float highlight_threshold_strength;/* 0..1 */
    float shadow_threshold_strength;   /* 0..1 */
    float detail_strength;             /* 1 = unchanged */
    float blurred_luminance_blend;     /* 0 = bilateral base layer, 1 = blurred luminance */
    float blurred_luminance_kernel_percent; /* of the view width */
    float middle_grey_bias_ev;
} ages_post_local_exposure_settings;
AGES_ASSERT_SIZE(ages_post_local_exposure_settings, 40);

typedef struct ages_post_dof_settings {
    float   fstop;                /* aperture; also the physical camera's exposure aperture */
    float   min_fstop;            /* widest the lens opens: blade curvature; 0 = straight blades */
    int32_t blade_count;          /* 4..16 */
    float   sensor_width_mm;
    float   squeeze_factor;       /* 1..2, anamorphic */
    float   focal_distance_m;     /* 0 = no focal plane; only depth_blur_radius_px then blurs */
    float   depth_blur_km_for_50; /* aerial blur: distance for half strength */
    float   depth_blur_radius_px; /* at 1920 pixels wide; 0 = off */
    float   petzval_bokeh;        /* -10..10, swirl; 0 = off */
    float   petzval_falloff;
    float   petzval_box_extent_x; /* 0..1, centred box with no swirl */
    float   petzval_box_extent_y;
    float   petzval_box_radius;   /* corner radius, 0..1 */
    float   aspect_ratio_scalar;
    float   barrel_radius;        /* lens barrel, cat's-eye bokeh */
    float   barrel_length;        /* 0 = off */
} ages_post_dof_settings;
AGES_ASSERT_SIZE(ages_post_dof_settings, 64);

typedef struct ages_post_bloom_settings {
    float    intensity;
    float    scatter_dispersion; /* scales the energy the kernel spreads away from its centre */
    float    size;               /* kernel size relative to the shorter view side, 0..1 */
    float    center_u;           /* kernel centre in the kernel image */
    float    center_v;
    float    prefilter_min;      /* boost bright pixels before the convolution; max < min disables */
    float    prefilter_max;
    float    prefilter_mult;
    float    buffer_scale;       /* padding, fraction of the view, so the bloom does not wrap */
    float    dirt_intensity;     /* lens dirt mask; 0 = off */
    float    dirt_tint[3];
    uint32_t kernel_id;          /* host id of the kernel image; 0 = the package's default. A change rebuilds it */
    uint32_t kernel_width;       /* pixels of the kernel image */
    uint32_t kernel_height;
} ages_post_bloom_settings;
AGES_ASSERT_SIZE(ages_post_bloom_settings, 64);

typedef struct ages_post_flare_settings {
    float intensity;
    float tint[3];
    float bokeh_size_percent; /* of the view width */
    float threshold;          /* only brighter pixels make flares */
    /* One RGBA per ghost: rgb = colour, a = position along the line through the screen centre. */
    float ghost_tints[AGES_POST_LENS_FLARE_COUNT * 4];
} ages_post_flare_settings;
AGES_ASSERT_SIZE(ages_post_flare_settings, 152);

typedef struct ages_post_settings {
    uint32_t size; uint32_t version;  /* AGES_POST_SETTINGS_VERSION */
    uint32_t features;                  /* AGES_POST_FEATURE_* wanted by this view */
    ages_post_exposure_settings       exposure;
    ages_post_local_exposure_settings local_exposure;
    ages_post_dof_settings            depth_of_field;
    ages_post_bloom_settings          bloom;
    ages_post_flare_settings          flares;
} ages_post_settings;
#define AGES_POST_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_post_settings, 384);

/* ---- quality -------------------------------------------------------------- */

#define AGES_POST_PRESET_DESKTOP   0
#define AGES_POST_PRESET_LOW_END   1
#define AGES_POST_PRESET_CINEMATIC 2

typedef struct ages_post_quality {
    uint32_t size; uint32_t version;  /* AGES_POST_QUALITY_VERSION */
    uint32_t feature_mask;              /* a feature runs only if set here and in the settings */
    uint32_t dof_gather_divisor;        /* 1 or 2 */
    uint32_t dof_gather_rings;
    float    dof_max_coc_percent;       /* largest circle-of-confusion radius, of the view width */
    uint32_t dof_scatter;               /* 0/1: draw bright bokeh as sprites */
    uint32_t dof_max_scatter_sprites;
    uint32_t local_exposure_grid_tile;  /* screen pixels per grid cell */
    uint32_t local_exposure_grid_depth; /* luminance slices */
    uint32_t bloom_fft_max_size;        /* power of two */
    uint32_t bloom_resolution_divisor;  /* 1, 2 or 4 */
    uint32_t reserved[4];               /* 0 */
} ages_post_quality;
#define AGES_POST_QUALITY_VERSION 1u
AGES_ASSERT_SIZE(ages_post_quality, 64);

/* ---- views and frames ----------------------------------------------------- */

typedef struct ages_post_view_desc {
    uint32_t size; uint32_t version;  /* AGES_POST_VIEW_DESC_VERSION */
    uint32_t flags;                     /* reserved, 0 */
    uint32_t _pad0;
    uint64_t user;
} ages_post_view_desc;
#define AGES_POST_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_post_view_desc, 24);

#define AGES_POST_FRAME_CAMERA_CUT   (1u << 0) /* drop histories, jump to the target exposure */
#define AGES_POST_FRAME_ORTHOGRAPHIC (1u << 1) /* no depth of field */

typedef struct ages_post_frame_input {
    uint32_t size; uint32_t version;  /* AGES_POST_FRAME_INPUT_VERSION */
    uint32_t view_width;                /* pixels of the view rect */
    uint32_t view_height;
    uint32_t buffer_width;              /* pixels of the render target, >= view */
    uint32_t buffer_height;
    float    horizontal_fov;            /* radians; focal length follows from this and sensor_width_mm */
    /* Device depth -> positive view depth in host units:
     *   perspective   1 / (p[0] * z + p[1])
     *   orthographic  p[2] * z + p[3] */
    float    depth_params[4];
    float    delta_time;                /* seconds since this view's previous build_frame */
    uint32_t frame_index;
    uint32_t flags;                     /* AGES_POST_FRAME_* */
    float    last_exposure;             /* read back from the GPU exposure buffer; 0 = not yet known */
    uint32_t reserved;                  /* 0 */
} ages_post_frame_input;
#define AGES_POST_FRAME_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_post_frame_input, 64);

/* ages_post_frame_output.passes */
#define AGES_POST_PASS_DEPTH_OF_FIELD (1u << 0)
#define AGES_POST_PASS_DOF_SCATTER    (1u << 1)
#define AGES_POST_PASS_HISTOGRAM      (1u << 2)
#define AGES_POST_PASS_LOCAL_EXPOSURE (1u << 3)
#define AGES_POST_PASS_APPLY_EXPOSURE (1u << 4)
#define AGES_POST_PASS_BLOOM          (1u << 5)
#define AGES_POST_PASS_LENS_FLARES    (1u << 6)
#define AGES_POST_PASS_DIRT_MASK      (1u << 7)

/* ages_post_frame_output.dirty */
#define AGES_POST_DIRTY_RESOURCES      (1u << 0) /* a size changed: reallocate */
#define AGES_POST_DIRTY_BOKEH_LUT      (1u << 1) /* aperture shape changed */
#define AGES_POST_DIRTY_BLOOM_KERNEL   (1u << 2) /* prepare the kernel again */
#define AGES_POST_DIRTY_HISTORY        (1u << 3) /* temporal histories invalid */
#define AGES_POST_DIRTY_EXPOSURE_RESET (1u << 4) /* write the target exposure without adapting */

/* Zero means the resource is not needed this frame. */
typedef struct ages_post_sizes {
    uint32_t dof_gather_width, dof_gather_height;
    uint32_t dof_tile_width, dof_tile_height;
    uint32_t dof_max_scatter_sprites;
    uint32_t dof_bokeh_lut_size;
    uint32_t histogram_buckets;
    uint32_t grid_width, grid_height, grid_depth;
    uint32_t blurred_width, blurred_height;
    uint32_t bloom_fft_width, bloom_fft_height;
    uint32_t flare_width, flare_height;
} ages_post_sizes;
AGES_ASSERT_SIZE(ages_post_sizes, 64);

typedef struct ages_post_frame_output {
    uint32_t size; uint32_t version;  /* AGES_POST_FRAME_OUTPUT_VERSION */
    uint32_t passes;                    /* AGES_POST_PASS_* to run */
    uint32_t dirty;                     /* AGES_POST_DIRTY_* */
    float    exposure;                  /* manual: the value applied; histogram: best CPU estimate */
    float    exposure_ev100;
    float    max_foreground_coc_px;     /* radius, full-resolution pixels */
    float    max_background_coc_px;
    ages_post_sizes sizes;
} ages_post_frame_output;
#define AGES_POST_FRAME_OUTPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_post_frame_output, 96);

typedef struct ages_post_view_info {
    uint32_t size; uint32_t version;  /* AGES_POST_VIEW_INFO_VERSION */
    uint32_t frames;                    /* build_frame calls so far */
    uint32_t passes;                    /* of the last frame */
    float    exposure;
    float    exposure_ev100;
    uint32_t history_valid;
    uint32_t _pad0;
    ages_post_sizes sizes;
} ages_post_view_info;
#define AGES_POST_VIEW_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_post_view_info, 96);

/* ---- GPU constants --------------------------------------------------------- *
 * Only 16-byte vectors, so this C layout is the HLSL cbuffer layout.
 * scripts/gen_post_hlsl.py emits the HLSL twin. Members are named x/y/z/w in
 * the comments. Track B may append rows inside a block before the first release;
 * it then updates the size asserts and tells the lead. */

typedef struct ages_post_f4 { float x, y, z, w; } ages_post_f4;
typedef struct ages_post_u4 { uint32_t x, y, z, w; } ages_post_u4;
AGES_ASSERT_SIZE(ages_post_f4, 16);
AGES_ASSERT_SIZE(ages_post_u4, 16);

typedef struct ages_post_gpu_view {
    ages_post_f4 view_size;    /* width, height, 1/width, 1/height */
    ages_post_f4 buffer_size;  /* width, height, 1/width, 1/height */
    ages_post_f4 depth_params; /* as ages_post_frame_input */
    ages_post_f4 time;         /* delta_time, units per metre, 0, 0 */
    ages_post_u4 frame;        /* frame_index, frame flags, passes, 0 */
} ages_post_gpu_view;

typedef struct ages_post_gpu_exposure {
    ages_post_f4 histogram;  /* log2 luminance scale, bias, smallest luminance, black bucket weight */
    ages_post_f4 percent;    /* low share, high share, min and max average luminance */
    ages_post_f4 adaptation; /* speed up, speed down, exponential slope up, down */
    ages_post_f4 apply;      /* 2^bias, grey multiplier, 1 = jump to target, transition distance (stops) */
} ages_post_gpu_exposure;

typedef struct ages_post_gpu_local_exposure {
    ages_post_f4 contrast;  /* highlight, shadow, detail strength, middle grey scale */
    ages_post_f4 threshold; /* highlight, shadow, highlight strength, shadow strength */
    ages_post_f4 blur;      /* blurred blend, blur radius in pixels, min EV100, max EV100 */
    ages_post_u4 grid;      /* width, height, depth, tile pixels */
} ages_post_gpu_local_exposure;

typedef struct ages_post_gpu_dof {
    ages_post_f4 coc;        /* background CoC radius at infinity px, focus distance units, max foreground px, max background px */
    ages_post_f4 depth_blur; /* radius px, 1/half-distance in 1/units, squeeze, aspect ratio scalar */
    ages_post_f4 aperture;   /* blade count (0 = circle), rotation rad, shape (0 circle, 1 straight, 2 rounded), f-stop */
    ages_post_f4 blades;     /* circumscribed and incircle radius per CoC radius, rounded blade radius, centre offset */
    ages_post_f4 petzval;    /* strength, falloff, exclusion extent x, extent y */
    ages_post_f4 barrel;     /* exclusion corner radius, barrel radius, barrel length, 0 */
    ages_post_u4 gather;     /* width, height, rings, divisor */
    ages_post_u4 tiles;      /* width, height, max sprites, bokeh LUT size */
} ages_post_gpu_dof;

typedef struct ages_post_gpu_bloom {
    ages_post_f4 setup;     /* intensity, scatter dispersion, size, buffer scale */
    ages_post_f4 kernel_info; /* centre u, centre v, width, height */
    ages_post_f4 prefilter; /* min, max, multiplier, 0 */
    ages_post_f4 dirt;      /* tint r, g, b, intensity */
    ages_post_u4 fft;       /* width, height, resolution divisor, 0 */
} ages_post_gpu_bloom;

typedef struct ages_post_gpu_flares {
    ages_post_f4 tint;   /* r, g, b, intensity */
    ages_post_f4 setup;  /* bokeh size in flare pixels, threshold on r+g+b, width, height */
    ages_post_f4 ghosts[AGES_POST_LENS_FLARE_COUNT]; /* r, g, b, scale about the screen centre */
} ages_post_gpu_flares;

typedef struct ages_post_gpu_constants {
    ages_post_gpu_view           view;
    ages_post_gpu_exposure       exposure;
    ages_post_gpu_local_exposure local_exposure;
    ages_post_gpu_dof            dof;
    ages_post_gpu_bloom          bloom;
    ages_post_gpu_flares         flares;
} ages_post_gpu_constants;
AGES_ASSERT_SIZE(ages_post_gpu_view, 80);
AGES_ASSERT_SIZE(ages_post_gpu_exposure, 64);
AGES_ASSERT_SIZE(ages_post_gpu_local_exposure, 64);
AGES_ASSERT_SIZE(ages_post_gpu_dof, 128);
AGES_ASSERT_SIZE(ages_post_gpu_bloom, 80);
AGES_ASSERT_SIZE(ages_post_gpu_flares, 160);
AGES_ASSERT_SIZE(ages_post_gpu_constants, 576);

/* ---- function table -------------------------------------------------------- */

typedef struct ages_post_api {
    uint32_t size; uint32_t version; /* sizeof(ages_post_api), AGES_POST_API_MINOR */

    /* ANY: fill `out` (size/version set by the caller) with the defaults:
     * every feature off, each block at UE 5.9's values. */
    ages_result (AGES_CALL *default_settings)(ages_plugin_ctx* ctx, ages_post_settings* out);
    /* ANY: AGES_POST_PRESET_*. */
    ages_result (AGES_CALL *quality_preset)(ages_plugin_ctx* ctx, int32_t preset, ages_post_quality* out);
    /* ANY: clamp in place; out_changed_features (may be null) gets the
     * AGES_POST_FEATURE_* bit of every block that had a value changed. */
    ages_result (AGES_CALL *clamp_settings)(ages_plugin_ctx* ctx, ages_post_settings* settings,
                                            uint32_t* out_changed_features);

    /* MAIN / READ. Until set, the quality is the DESKTOP preset. */
    ages_result (AGES_CALL *set_quality)(ages_plugin_ctx* ctx, const ages_post_quality* quality);
    ages_result (AGES_CALL *get_quality)(ages_plugin_ctx* ctx, ages_post_quality* out);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, const ages_post_view_desc* desc, ages_post_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_post_view view);
    /* READ */
    ages_result (AGES_CALL *view_info)(ages_plugin_ctx* ctx, ages_post_view view, ages_post_view_info* out);

    /* MAIN, once per view per rendered frame. `settings` is clamped internally
     * (the caller's copy is not changed). `out` and `out_constants` must not be
     * null; their size/version prefix is set by the caller on `out` only. */
    ages_result (AGES_CALL *build_frame)(ages_plugin_ctx* ctx, ages_post_view view,
                                         const ages_post_frame_input* input, const ages_post_settings* settings,
                                         ages_post_frame_output* out, ages_post_gpu_constants* out_constants);

    /* ANY: EV100 of a camera. */
    ages_result (AGES_CALL *camera_ev100)(ages_plugin_ctx* ctx, float fstop, float shutter_speed, float iso,
                                          float* out_ev100);
    /* ANY: signed circle-of-confusion radius in full-resolution pixels for each
     * view depth in metres: negative in front of the focal plane, positive
     * behind it; 0 everywhere when depth of field is disabled. For gizmos,
     * plots and tests. Quality limits are not applied. */
    ages_result (AGES_CALL *dof_coc_radius)(ages_plugin_ctx* ctx, const ages_post_settings* settings,
                                            const ages_post_frame_input* input, const float* view_depths_m,
                                            float* out_coc_px, uint32_t count);
    /* ANY: local exposure gain (linear) for a uniform region at each luminance,
     * given as log2 (EV100 under the extended range), under the manual exposure
     * of `settings`. For the curve plot. */
    ages_result (AGES_CALL *local_exposure_curve)(ages_plugin_ctx* ctx, const ages_post_settings* settings,
                                                  const float* luminance_ev100, float* out_gain, uint32_t count);
} ages_post_api;
AGES_ASSERT_SIZE(ages_post_api, 8 + 12 * 8);

AGES_END_C

#endif /* AGES_POST_H */
