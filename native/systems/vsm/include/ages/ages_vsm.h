/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_vsm.h - virtual shadow maps: the CPU-side system API (library "vsm").
 *
 * Lead-owned contract (docs/systems/vsm/DESIGN.md). Our own code: this header
 * contains no Unreal Engine source. It describes only what crosses between the
 * native library and the host's GPU passes. The library itself ports the
 * Unreal Engine 5.9 CPU logic (clipmap setup, cache entries, invalidation lists,
 * id allocation, render-view setup) into native/systems/vsm/epic/ (EULA only).
 *
 * What is native and what is GPU (DESIGN.md section 1):
 *  - native (this API): lights, views and shadow casters; per light x view cache
 *    entries; clipmap level placement and panning; local-light (spot, point) mip
 *    selection and matrices; shadow-map id allocation each frame and the
 *    previous-to-current id mapping (ages_vsm_next_data); instance invalidation
 *    work lists; static/dynamic caster classification; projection records;
 *    raster views; frame constants; resolution bias from GPU feedback.
 *  - GPU (host-run kernels, ported HLSL): page marking, page table, physical
 *    page allocation and LRU, page clears, rasterising casters into pages,
 *    static/dynamic merge, per-page HZB, invalidation of pages, projection.
 *  The library never touches a GPU resource. It tells the host what to allocate
 *  (ages_vsm_resource_desc) and what to upload each frame.
 *
 * GPU-only formats are opaque here. Projection records (AGES_VSM_PROJECTION_
 * RECORD_SIZE bytes each), frame constants (ages_vsm_frame_constants), the page
 * table, page flags and physical-page metadata are laid out by the GPU kernels.
 * AGES_VSM_GPU_FORMAT versions all of them together; a host must refuse a
 * library (or a hot-swap) whose query("gpu_format") differs from its shaders.
 * The GPU-facing records that ARE defined here (next data, raster view, gpu
 * instance, invalidation item) follow the GPU layout rule as well: 4-byte
 * scalars only, 16-byte rows, size a multiple of 16. Their HLSL twins live in
 * Packages/com.twest.ages.shadows/Shaders/Contract/AgesVsmGpu.hlsl.
 *
 * Conventions (all in the host's own space, see ages_space; nothing is converted):
 *  - lengths are host units; absolute positions are double (large worlds);
 *  - CPU structs: matrices are float[16], column-major, column vectors (p' = M*p);
 *  - GPU records: a 4x4 matrix is stored as 4 rows, row i = (M[i][0..3]), so HLSL
 *    computes p'.i = dot(row_i, p) with no packing pragma; a 3x4 affine likewise;
 *  - "translated world" = world + pre_view_translation, where pre_view_translation
 *    is a double split into high and low floats (high + low == the double);
 *  - shadow clip space: x, y in [-1, 1] with y up; depth is reversed (1 = near,
 *    0 = far); shadow UV = (0.5 + 0.5 x, 0.5 - 0.5 y);
 *  - a shadow-map id ("vsm id") is an int32 slot index valid for ONE frame.
 *    Ids are repacked every frame; ages_vsm_next_data maps last frame's ids to
 *    this frame's so the GPU keeps cached pages. Light and caster HANDLES are
 *    stable (they survive hot-swaps); vsm ids are not handles.
 *
 * Threading (docs/ARCHITECTURE.md section 4): every function is MAIN unless
 * marked RANGE (job-safe over a disjoint index range) or READ (concurrent with
 * other READ and RANGE calls, never with MAIN).
 *
 * Frame order (DESIGN.md section 4):
 *   begin_frame
 *   invalidation_begin/range/end(PRE)   -> host dispatches GPU invalidation
 *                                          against LAST frame's page data and
 *                                          OLD instance transforms
 *   (host uploads this frame's caster instances)
 *   invalidation_begin/range/end(POST)  -> GPU invalidation with NEW transforms
 *   setup_lights_range (N x RANGE over the frame's view/light pairs)
 *   commit_setup                        -> ids, next data, projection records,
 *                                          raster views, frame constants
 *   get_* (READ)                        -> host uploads, runs the GPU passes
 *   end_frame
 *   submit_feedback (any later frame, when the GPU readback arrives)
 */
#ifndef AGES_VSM_H
#define AGES_VSM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_VSM_NAME       "vsm"
#define AGES_VSM_API_MAJOR  1u
#define AGES_VSM_API_MINOR  0u
#define AGES_VSM_STATE_SCHEMA 1u
/* Version of every GPU-side format (opaque records, constants, page table,
 * metadata, the structs below). Must equal the shaders' AGES_VSM_GPU_FORMAT. */
#define AGES_VSM_GPU_FORMAT 1u

/* ---- fixed geometry of the virtual address space (matches the kernels) ---- */
#define AGES_VSM_PAGE_SIZE              128u   /* texels per page side */
#define AGES_VSM_LEVEL0_DIM_PAGES       128u   /* pages per side at mip 0 */
#define AGES_VSM_MAX_MIP_LEVELS         8u
#define AGES_VSM_VIRTUAL_RESOLUTION     16384u /* texels per side at mip 0 */
#define AGES_VSM_MAX_SINGLE_PAGE_MAPS   8192u  /* ids [0, this) are single-page maps */
#define AGES_VSM_RASTER_WINDOW_PAGES    4u     /* hardware raster window, in pages */
#define AGES_VSM_PROJECTION_RECORD_SIZE 368u   /* bytes per projection record (opaque) */
#define AGES_VSM_FRAME_CONSTANT_WORDS   128u   /* uint32 words in ages_vsm_frame_constants */
#define AGES_VSM_STAT_WORDS             32u

/* ---- handles (stable across hot-swaps; 0 = null) ------------------------- */
AGES_DEFINE_HANDLE(ages_vsm_light);
AGES_DEFINE_HANDLE(ages_vsm_view);
AGES_DEFINE_HANDLE(ages_vsm_caster);

/* ---- configuration ------------------------------------------------------- */
#define AGES_VSM_CFG_CACHE                       (1u << 0)  /* keep pages across frames */
#define AGES_VSM_CFG_STATIC_SEPARATE             (1u << 1)  /* separate static slice; needs CACHE */
#define AGES_VSM_CFG_RECEIVER_MASK_DIRECTIONAL   (1u << 2)
#define AGES_VSM_CFG_RECEIVER_MASK_LOCAL         (1u << 3)
#define AGES_VSM_CFG_HZB_OCCLUSION               (1u << 4)  /* per-page HZB caster culling */
#define AGES_VSM_CFG_DYNAMIC_RESOLUTION          (1u << 5)  /* global bias from pool pressure */
#define AGES_VSM_CFG_FORCE_INVALIDATE_DIRECTIONAL (1u << 6) /* clipmaps always uncached */
#define AGES_VSM_CFG_FORCE_INVALIDATE_LOCAL      (1u << 7)  /* non-distant local lights always uncached */
#define AGES_VSM_CFG_CULL_BACKFACING_PIXELS      (1u << 8)
#define AGES_VSM_CFG_CULL_DYNAMIC_TIGHTLY        (1u << 9)
#define AGES_VSM_CFG_ALLOCATE_VIA_LRU            (1u << 10)
#define AGES_VSM_CFG_INVALIDATE_RADIUS_CULL      (1u << 11) /* CPU light-radius test on invalidations */

/* Every field has a meaning-preserving default from config_defaults(), which
 * converts the reference defaults (centimetre units) to the host's
 * meters_per_unit. Distances are host units; levels are absolute clipmap levels
 * (level L covers radius 2^(L+1) host units and may be negative). */
typedef struct ages_vsm_config {
    uint32_t size; uint32_t version;          /* AGES_VSM_CONFIG_VERSION */
    uint32_t flags;                           /* AGES_VSM_CFG_* */
    uint32_t max_physical_pages;              /* pool capacity (pages per slice) */
    uint32_t max_texture_dim;                 /* host GPU 2D texture limit, power of two */
    int32_t  clipmap_first_level;
    int32_t  clipmap_last_level;
    int32_t  clipmap_first_coarse_level;      /* -1 = no coarse levels */
    int32_t  clipmap_last_coarse_level;
    int32_t  mark_coarse_pages_directional;   /* 0 off, 1 on, 2 on + keep coarse dynamic pages cached */
    int32_t  mark_coarse_pages_local;         /* same values */
    int32_t  mip_mode_local;                  /* 0 all mips, 1 even, 2 odd */
    int32_t  distant_light_mode;              /* 0 off, 1 auto (single-page when coarse enough), 2 always */
    int32_t  deferred_invalidation_budget;    /* pages per frame: -1 unbounded, 0 off */
    uint32_t max_page_age_frames;             /* unrequested cached pages live this long; 0 = forever */
    uint32_t max_light_age_frames;            /* unreferenced lights keep their pages this long */
    uint32_t frames_static_threshold;         /* frames without invalidation before a caster is static */
    uint32_t light_active_frame_count;        /* frames over which a moved light's mobility decays to 0 */
    uint32_t min_camera_viewport_width;       /* clamp for clipmap resolution; 0 = off */
    float    clipmap_z_range_scale;           /* depth range of a level relative to its radius */
    float    resolution_lod_bias_directional;
    float    resolution_lod_bias_directional_moving;
    float    resolution_lod_bias_local;
    float    resolution_lod_bias_local_moving;
    float    dynamic_res_max_lod_bias;
    float    dynamic_res_max_page_pool_load;  /* 0..1 fraction of the pool */
    float    coarse_page_pixel_threshold_dynamic;
    float    coarse_page_pixel_threshold_static;
    float    coarse_page_pixel_threshold_dynamic_cluster; /* cluster (virtual-geometry) casters */
    float    normal_bias;
    float    screen_ray_length;
    int32_t  smrt_ray_count_local;
    int32_t  smrt_samples_per_ray_local;
    float    smrt_extrapolate_max_slope_local;
    float    smrt_texel_dither_scale_local;
    float    smrt_max_slope_bias_local;
    float    smrt_max_ray_angle_from_light;   /* radians */
    int32_t  smrt_ray_count_directional;
    int32_t  smrt_samples_per_ray_directional;
    float    smrt_extrapolate_max_slope_directional;
    float    smrt_texel_dither_scale_directional;
    float    smrt_ray_length_scale_directional;
    uint32_t smrt_adaptive_ray_count;         /* 0 or 1 */
    uint32_t _pad0;
} ages_vsm_config;
#define AGES_VSM_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_config, 176);

/* What the host must allocate. Valid after set_config and refreshed by every
 * commit_setup (page-table sizes follow the number of shadow maps). When
 * `generation` changes the host reallocates; if AGES_VSM_RES_DROP_GPU_CACHE is
 * set it must also clear the physical-page metadata (all cached pages lost). */
#define AGES_VSM_RES_DROP_GPU_CACHE (1u << 0)
typedef struct ages_vsm_resource_desc {
    uint32_t size; uint32_t version;          /* AGES_VSM_RESOURCE_DESC_VERSION */
    uint32_t gpu_format;                      /* AGES_VSM_GPU_FORMAT of this build */
    uint32_t generation;
    uint32_t flags;                           /* AGES_VSM_RES_* (since the previous generation) */
    uint32_t max_physical_pages;              /* pages per slice actually used */
    uint32_t pool_width, pool_height;         /* physical pool, texels, R32_UINT 2D array */
    uint32_t pool_width_pages;                /* power of two */
    uint32_t pool_slices;                     /* 1 = dynamic only, 2 = dynamic + static */
    uint32_t hzb_width, hzb_height;           /* per-page HZB pool, 0 if HZB is off */
    uint32_t hzb_mips, hzb_slices;
    uint32_t page_table_width, page_table_height, page_table_mips; /* R32_UINT; also page flags (with mips) and request flags */
    uint32_t receiver_mask_width, receiver_mask_height, receiver_mask_mips; /* 0 if off */
    uint32_t projection_buffer_bytes;         /* slots x AGES_VSM_PROJECTION_RECORD_SIZE */
    uint32_t page_list_ints;                  /* physical page lists (int32 elements) */
    uint32_t page_rect_count;                 /* uint4 rect bounds (uncached and allocated each) */
    uint32_t dirty_flag_words;                /* uint32 elements */
    uint32_t dynamic_primitive_words;         /* uint32 words of the cast-as-dynamic bitset */
    uint32_t _pad0;
} ages_vsm_resource_desc;
#define AGES_VSM_RESOURCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_resource_desc, 104);

/* ---- lights -------------------------------------------------------------- */
#define AGES_VSM_LIGHT_DIRECTIONAL 0
#define AGES_VSM_LIGHT_POINT       1
#define AGES_VSM_LIGHT_SPOT        2

#define AGES_VSM_LIGHT_FORCE_INVALIDATE (1u << 0) /* never cache this light */

typedef struct ages_vsm_light_desc {
    uint32_t size; uint32_t version;          /* AGES_VSM_LIGHT_DESC_VERSION */
    int32_t  type;                            /* AGES_VSM_LIGHT_* */
    uint32_t flags;                           /* AGES_VSM_LIGHT_* flags */
    double   position[3];                     /* point, spot */
    float    direction[3];                    /* unit; the way light travels (light -> scene); directional, spot */
    float    radius;                          /* attenuation radius; point, spot */
    float    outer_cone_angle;                /* half angle, radians; spot */
    float    source_radius;                   /* point, spot: emitter radius (host units); directional: tan(half source angle) */
    float    resolution_lod_bias;             /* per-light bias added to the config bias */
    float    texel_dither_scale;
    uint32_t lighting_channel_mask;
    uint32_t _pad0;
} ages_vsm_light_desc;
#define AGES_VSM_LIGHT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_light_desc, 80);

/* ---- views (cameras that receive shadows) -------------------------------- */
#define AGES_VSM_VIEW_TRANSIENT (1u << 0) /* no persistent cache (previews, thumbnails) */

typedef struct ages_vsm_view_desc {
    uint32_t size; uint32_t version;          /* AGES_VSM_VIEW_DESC_VERSION */
    uint32_t flags;                           /* AGES_VSM_VIEW_* */
    uint32_t _pad0;
    double   origin[3];                       /* camera position */
    float    world_to_view_rotation[16];      /* rotation only; translation is -origin */
    float    view_to_clip[16];                /* the camera projection the host renders with */
    int32_t  viewport_width, viewport_height; /* pixels */
    float    ortho_focus_distance;            /* orthographic cameras: distance to the view target, 0 = none */
    uint32_t _pad1;
} ages_vsm_view_desc;
#define AGES_VSM_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_view_desc, 184);

/* ---- shadow casters ------------------------------------------------------ */
/* A caster is one host object (a mesh renderer, one virtual-geometry instance,
 * an instanced batch) that owns a contiguous range of records in the host's
 * caster-instance GPU buffer (ages_vsm_gpu_instance). Its handle index is the
 * "primitive index" the GPU sees (ages_vsm_gpu_instance.primitive_index). */
#define AGES_VSM_CASTER_CAST_SHADOW  (1u << 0)
#define AGES_VSM_CASTER_OFTEN_MOVING (1u << 1) /* start as dynamic (movable / animated) */
#define AGES_VSM_CASTER_DEFORMABLE   (1u << 2) /* shape changes without moving (skinned): invalidates every frame */
#define AGES_VSM_CASTER_CLUSTERED    (1u << 3) /* virtual-geometry caster (cluster raster path) */
#define AGES_VSM_CASTER_HIDDEN       (1u << 4)

#define AGES_VSM_INVALIDATE_AUTO   0 /* invalidate when moved or changed */
#define AGES_VSM_INVALIDATE_ALWAYS 1 /* invalidate every frame */
#define AGES_VSM_INVALIDATE_RIGID  2 /* only when moved */
#define AGES_VSM_INVALIDATE_STATIC 3 /* never: treat as static even when moved */

typedef struct ages_vsm_caster_desc {
    uint32_t size; uint32_t version;          /* AGES_VSM_CASTER_DESC_VERSION */
    uint32_t first_instance;                  /* range in the host's caster-instance buffer */
    uint32_t instance_count;
    uint32_t flags;                           /* AGES_VSM_CASTER_* */
    int32_t  invalidation_mode;               /* AGES_VSM_INVALIDATE_* */
    double   bounds_center[3];                /* world bounding sphere */
    float    bounds_radius;
    uint32_t _pad0;
} ages_vsm_caster_desc;
#define AGES_VSM_CASTER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_caster_desc, 56);

#define AGES_VSM_EVENT_MOVED    1 /* transform changed (instance range unchanged) */
#define AGES_VSM_EVENT_DEFORMED 2 /* shape changed in place */
#define AGES_VSM_EVENT_REVEALED 3 /* the host's own CPU culling made it visible again */

typedef struct ages_vsm_caster_event {
    ages_vsm_caster caster;
    int32_t  type;                            /* AGES_VSM_EVENT_* */
    uint32_t _pad0;
} ages_vsm_caster_event;
AGES_ASSERT_SIZE(ages_vsm_caster_event, 16);

/* ---- frames -------------------------------------------------------------- */
/* One (view, light) pair = one shadow for one camera: a clipmap for a
 * directional light, a single map for a spot light, six faces for a point light. */
typedef struct ages_vsm_view_light {
    ages_vsm_view  view;
    ages_vsm_light light;
} ages_vsm_view_light;
AGES_ASSERT_SIZE(ages_vsm_view_light, 16);

#define AGES_VSM_FRAME_CACHE_DISABLED (1u << 0) /* render everything uncached this frame */
#define AGES_VSM_FRAME_DROP_ALL       (1u << 1) /* forget every cached page (and the pool contents) */

typedef struct ages_vsm_frame_desc {
    uint32_t size; uint32_t version;          /* AGES_VSM_FRAME_DESC_VERSION */
    uint32_t frame_number;                    /* host frame counter, +1 per rendered frame */
    uint32_t flags;                           /* AGES_VSM_FRAME_* */
    const ages_vsm_view_light* pairs;         /* the shadows wanted this frame; caller-owned, call-only */
    uint32_t pair_count;
    uint32_t _pad0;
} ages_vsm_frame_desc;
#define AGES_VSM_FRAME_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_frame_desc, 32);

#define AGES_VSM_INFO_RESOURCES_CHANGED (1u << 0) /* get_resource_desc has a new generation */
#define AGES_VSM_INFO_PREV_GPU_DATA     (1u << 1) /* last frame's GPU page data is usable (caching path) */
#define AGES_VSM_INFO_ANY_TO_RENDER     (1u << 2) /* at least one raster view this frame */

typedef struct ages_vsm_frame_info {
    uint32_t size; uint32_t version;          /* AGES_VSM_FRAME_INFO_VERSION */
    uint32_t frame_number;
    uint32_t flags;                           /* AGES_VSM_INFO_* */
    uint32_t pair_count;
    uint32_t num_shadow_map_slots;            /* ids in [0, this) are valid this frame */
    uint32_t num_full_shadow_maps;
    uint32_t num_single_page_shadow_maps;
    uint32_t projection_record_count;
    uint32_t next_data_count;
    uint32_t raster_view_count;
    uint32_t light_binding_count;
    uint32_t dynamic_primitive_word_count;
    uint32_t _pad0;
} ages_vsm_frame_info;
#define AGES_VSM_FRAME_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_frame_info, 56);

/* Which shadow-map ids a (view, light) pair got this frame. The projection pass
 * uses it to find the main light's clipmap; local lights use it for channels. */
#define AGES_VSM_BINDING_RENDER      (1u << 0) /* has raster views this frame */
#define AGES_VSM_BINDING_UNCACHED    (1u << 1)
#define AGES_VSM_BINDING_DISTANT     (1u << 2) /* single-page map */
#define AGES_VSM_BINDING_DIRECTIONAL (1u << 3)

typedef struct ages_vsm_light_binding {
    ages_vsm_view  view;
    ages_vsm_light light;
    int32_t  vsm_id;                          /* first id; -1 if no slot was free */
    uint32_t map_count;                       /* clipmap levels, 6 faces, or 1 */
    uint32_t flags;                           /* AGES_VSM_BINDING_* */
    uint32_t first_raster_view;               /* range in get_raster_views */
    uint32_t raster_view_count;
    uint32_t _pad0;
} ages_vsm_light_binding;
AGES_ASSERT_SIZE(ages_vsm_light_binding, 40);

/* Opaque cbuffer contents for every kernel (layout owned by the GPU kernels). */
typedef struct ages_vsm_frame_constants {
    uint32_t words[AGES_VSM_FRAME_CONSTANT_WORDS];
} ages_vsm_frame_constants;
AGES_ASSERT_SIZE(ages_vsm_frame_constants, 512);

/* ---- GPU-facing records (layout also in AgesVsmGpu.hlsl) ------------------- */
#define AGES_VSM_NEXT_KEEP_PAGE (1u << 0)
#define AGES_VSM_NEXT_ID_VALID  (1u << 1)

/* Indexed by LAST frame's vsm id; next_data_count entries (missing = drop). */
typedef struct ages_vsm_next_data {
    uint32_t flags;                           /* AGES_VSM_NEXT_* */
    int32_t  next_id;                         /* this frame's id */
    int32_t  page_offset_x, page_offset_y;    /* clipmap pan, pages */
} ages_vsm_next_data;
AGES_ASSERT_SIZE(ages_vsm_next_data, 16);

#define AGES_VSM_VIEW_FLAG_UNCACHED          (1u << 0)
#define AGES_VSM_VIEW_FLAG_RECEIVER_MASK     (1u << 1)
#define AGES_VSM_VIEW_FLAG_HZB_TEST          (1u << 2) /* prev_* fields are valid */
#define AGES_VSM_VIEW_FLAG_ORTHO             (1u << 3)
#define AGES_VSM_VIEW_FLAG_NEAR_CLIP         (1u << 4)
#define AGES_VSM_VIEW_FLAG_DISTANCE_CULL     (1u << 5) /* range_cull_distance is valid */
#define AGES_VSM_VIEW_FLAG_MIN_RADIUS_CULL   (1u << 6) /* min_screen_radius is valid */

/* One render target view: one shadow map (clipmap level, cube face, spot map)
 * at one mip. Clipmap levels have one mip; local maps get one view per mip.
 * Matrices are rows (see conventions). prev_translated_world_to_clip is last
 * frame's matrix for the same map, rebased to THIS frame's pre_view_translation. */
typedef struct ages_vsm_raster_view {
    float    translated_world_to_clip[16];      /* 4 rows of 4: row i at [4i, 4i+4) */
    float    prev_translated_world_to_clip[16]; /* same layout */
    float    pre_view_translation_high[3];
    int32_t  target_id;                       /* vsm id written to */
    float    pre_view_translation_low[3];
    uint32_t mip_level_and_count;             /* mip | (mip count << 8) */
    float    lod_scale;                       /* pixels per unit of error (ortho) or LOD scale (perspective) */
    float    range_cull_distance;
    float    dynamic_depth_cull_min;          /* reversed-Z depth range for dynamic casters */
    float    dynamic_depth_cull_max;
    uint32_t flags;                           /* AGES_VSM_VIEW_FLAG_* */
    uint32_t lighting_channel_mask;
    int32_t  prev_target_id;                  /* last frame's id of this map, -1 = none */
    float    min_screen_radius;               /* pixels at mip 0 */
    float    light_origin_or_dir[4];          /* xyz translated light position (w = 1) or direction (w = 0) */
} ages_vsm_raster_view;
AGES_ASSERT_SIZE(ages_vsm_raster_view, 208);

#define AGES_VSM_INSTANCE_VALID       (1u << 0)
#define AGES_VSM_INSTANCE_CAST_SHADOW (1u << 1)
#define AGES_VSM_INSTANCE_CLUSTERED   (1u << 2) /* rasterised by the cluster (virtual-geometry) path */
#define AGES_VSM_INSTANCE_HIDDEN      (1u << 3)

/* Host-filled, one per caster instance, in a structured buffer. The library
 * never reads it; it only refers to ranges of it. */
typedef struct ages_vsm_gpu_instance {
    float    local_to_world[12];              /* 3 rows of 4 (3x4 affine), world (not translated) */
    float    local_bounds_center[3];
    uint32_t primitive_index;                 /* the owning caster's handle index */
    float    local_bounds_extent[3];
    uint32_t flags;                           /* AGES_VSM_INSTANCE_* */
    uint32_t user[4];                         /* binding-defined (cluster instance index, draw id, ...) */
} ages_vsm_gpu_instance;
AGES_ASSERT_SIZE(ages_vsm_gpu_instance, 96);

/* GPU invalidation work: up to AGES_VSM_INVALIDATION_BATCH instances of one
 * shadow map. payload = (vsm_id << 8) | AGES_VSM_INVALIDATION_* flags. */
#define AGES_VSM_INVALIDATION_BATCH        64u
#define AGES_VSM_INVALIDATION_FORCE_STATIC (1u << 0)
typedef struct ages_vsm_invalidation_item {
    uint32_t first_instance;
    uint32_t instance_count;
    uint32_t payload;
    uint32_t _pad0;
} ages_vsm_invalidation_item;
AGES_ASSERT_SIZE(ages_vsm_invalidation_item, 16);

#define AGES_VSM_PHASE_PRE  0 /* removed and moved casters, old transforms, last frame's ids */
#define AGES_VSM_PHASE_POST 1 /* added and moved casters, new transforms; static transitions */

typedef struct ages_vsm_invalidation_info {
    uint32_t size; uint32_t version;          /* AGES_VSM_INVALIDATION_INFO_VERSION */
    int32_t  phase;
    uint32_t event_count;                     /* RANGE indices are [0, event_count) */
    uint32_t max_items_per_event;             /* output bound per event for invalidation_range */
    uint32_t end_item_bound;                  /* output bound for invalidation_end */
} ages_vsm_invalidation_info;
#define AGES_VSM_INVALIDATION_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_invalidation_info, 24);

/* ---- feedback and stats -------------------------------------------------- */
/* Indices into the GPU stats words (same order as the kernels write them). */
#define AGES_VSM_STAT_REQUESTED_PAGES           0
#define AGES_VSM_STAT_STATIC_CACHED_PAGES       1
#define AGES_VSM_STAT_STATIC_INVALIDATED_PAGES  2
#define AGES_VSM_STAT_DYNAMIC_CACHED_PAGES      3
#define AGES_VSM_STAT_DYNAMIC_INVALIDATED_PAGES 4
#define AGES_VSM_STAT_EMPTY_PAGES               5
#define AGES_VSM_STAT_MESH_INSTANCES_TOTAL      6
#define AGES_VSM_STAT_MESH_INSTANCES_DRAWN      7
#define AGES_VSM_STAT_MESH_INSTANCES_HZB_CULLED 8
#define AGES_VSM_STAT_MESH_INSTANCES_PAGE_CULLED 9
#define AGES_VSM_STAT_MESH_INSTANCES_RECT_CULLED 10
#define AGES_VSM_STAT_MESH_INSTANCES_FRUSTUM_CULLED 11
#define AGES_VSM_STAT_PAGES_TO_MERGE            12
#define AGES_VSM_STAT_PAGES_TO_CLEAR            13
#define AGES_VSM_STAT_HZB_PAGES_BUILT           14
#define AGES_VSM_STAT_ALLOCATED_NEW             15
#define AGES_VSM_STAT_CLUSTERS_HW               16
#define AGES_VSM_STAT_CLUSTERS_SW               17
#define AGES_VSM_STAT_TRIANGLES                 18
#define AGES_VSM_STAT_CLUSTER_INSTANCES_MAIN    19
#define AGES_VSM_STAT_CLUSTER_INSTANCES_POST    20
#define AGES_VSM_STAT_COUNT                     21

#define AGES_VSM_OVERFLOW_MARKING_QUEUE   (1u << 0)
#define AGES_VSM_OVERFLOW_PAGE_POOL       (1u << 2)
#define AGES_VSM_OVERFLOW_VISIBLE_INSTANCES (1u << 3)

typedef struct ages_vsm_gpu_feedback {
    uint32_t size; uint32_t version;          /* AGES_VSM_GPU_FEEDBACK_VERSION */
    uint32_t frame_number;                    /* the frame the GPU data came from */
    int32_t  free_physical_pages;             /* negative = requests not served (pool overflow) */
    float    global_resolution_lod_bias;      /* the bias that frame used (from its constants) */
    uint32_t overflow_flags;                  /* AGES_VSM_OVERFLOW_* */
    uint32_t stat_count;                      /* valid words in stats (0 if stats are off) */
    uint32_t _pad0;
    uint32_t stats[AGES_VSM_STAT_WORDS];      /* AGES_VSM_STAT_* */
} ages_vsm_gpu_feedback;
#define AGES_VSM_GPU_FEEDBACK_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_gpu_feedback, 160);

typedef struct ages_vsm_stats {
    uint32_t size; uint32_t version;          /* AGES_VSM_STATS_VERSION */
    uint32_t light_count, view_count, caster_count, dynamic_caster_count;
    uint32_t cache_entry_count;               /* light x view entries, referenced or not */
    uint32_t unreferenced_entry_count;
    uint32_t last_feedback_frame;
    int32_t  last_free_physical_pages;
    float    global_resolution_lod_bias;      /* the bias the next commit_setup will use */
    uint32_t last_overflow_flags;
    uint32_t last_stats[AGES_VSM_STAT_WORDS]; /* from the last feedback */
} ages_vsm_stats;
#define AGES_VSM_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_vsm_stats, 176);

/* ---- function table (ages_plugin_desc.api) ------------------------------- */
/* Out-arrays: the host passes an ages_view with capacity in `count` and
 * stride = sizeof(element); the library writes up to count elements and the
 * written count to *out_count. AGES_ERR_BUFFER_TOO_SMALL leaves the required
 * count in *out_count and writes nothing. Sizes are known from frame_info. */
typedef struct ages_vsm_api {
    uint32_t size; uint32_t version;          /* sizeof, AGES_VSM_API_MINOR */

    /* config and resources */
    ages_result (AGES_CALL *config_defaults)(ages_plugin_ctx* ctx, ages_vsm_config* out);                 /* READ */
    ages_result (AGES_CALL *set_config)(ages_plugin_ctx* ctx, const ages_vsm_config* config);             /* MAIN */
    ages_result (AGES_CALL *get_config)(ages_plugin_ctx* ctx, ages_vsm_config* out);                      /* READ */
    ages_result (AGES_CALL *get_resource_desc)(ages_plugin_ctx* ctx, ages_vsm_resource_desc* out);        /* READ */

    /* lights: the library tracks movement (mobility) from update calls */
    ages_result (AGES_CALL *light_create)(ages_plugin_ctx* ctx, const ages_vsm_light_desc* desc, ages_vsm_light* out);
    ages_result (AGES_CALL *light_update)(ages_plugin_ctx* ctx, ages_vsm_light light, const ages_vsm_light_desc* desc);
    ages_result (AGES_CALL *light_destroy)(ages_plugin_ctx* ctx, ages_vsm_light light);

    /* views: update every frame the camera renders */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, const ages_vsm_view_desc* desc, ages_vsm_view* out);
    ages_result (AGES_CALL *view_update)(ages_plugin_ctx* ctx, ages_vsm_view view, const ages_vsm_view_desc* desc);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_vsm_view view);

    /* casters, batched. create queues an "added" invalidation (POST), update a
     * "moved" one (PRE and POST), destroy a "removed" one (PRE); the handle dies
     * after invalidation_end(PRE) of the next frame. */
    ages_result (AGES_CALL *caster_create)(ages_plugin_ctx* ctx, const ages_vsm_caster_desc* descs, uint32_t count, ages_vsm_caster* out);
    ages_result (AGES_CALL *caster_update)(ages_plugin_ctx* ctx, const ages_vsm_caster* casters, const ages_vsm_caster_desc* descs, uint32_t count);
    ages_result (AGES_CALL *caster_notify)(ages_plugin_ctx* ctx, const ages_vsm_caster_event* events, uint32_t count);
    ages_result (AGES_CALL *caster_destroy)(ages_plugin_ctx* ctx, const ages_vsm_caster* casters, uint32_t count);

    /* frame */
    ages_result (AGES_CALL *begin_frame)(ages_plugin_ctx* ctx, const ages_vsm_frame_desc* desc, ages_vsm_frame_info* out);
    ages_result (AGES_CALL *invalidation_begin)(ages_plugin_ctx* ctx, int32_t phase, ages_vsm_invalidation_info* out);
    /* RANGE over [begin, end) of the phase's events; writes at most
     * (end - begin) * max_items_per_event items into out_items. */
    ages_result (AGES_CALL *invalidation_range)(ages_plugin_ctx* ctx, int32_t phase, uint32_t begin, uint32_t end,
                                                uint32_t worker_index, const ages_view* out_items, uint32_t* out_count);
    ages_result (AGES_CALL *invalidation_end)(ages_plugin_ctx* ctx, int32_t phase, ages_view out_items, uint32_t* out_count);
    /* RANGE over [begin, end) of frame_desc.pairs: clipmap / local-light setup,
     * cache-entry update and projection data for each pair. */
    ages_result (AGES_CALL *setup_lights_range)(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end, uint32_t worker_index);
    /* Id allocation (directional, local, then unreferenced), next data,
     * raster views, frame constants. Fills the counts in *out. */
    ages_result (AGES_CALL *commit_setup)(ages_plugin_ctx* ctx, ages_vsm_frame_info* out);
    ages_result (AGES_CALL *get_light_bindings)(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count);          /* READ */
    /* Sparse projection records: ids (uint32) and records (AGES_VSM_PROJECTION_RECORD_SIZE bytes each, stride = that size). */
    ages_result (AGES_CALL *get_projection_records)(ages_plugin_ctx* ctx, ages_view out_ids, ages_view out_records, uint32_t* out_count); /* READ */
    ages_result (AGES_CALL *get_next_data)(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count);               /* READ */
    ages_result (AGES_CALL *get_raster_views)(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count);            /* READ */
    ages_result (AGES_CALL *get_frame_constants)(ages_plugin_ctx* ctx, ages_vsm_frame_constants* out);              /* READ */
    /* Bitset by primitive (caster handle) index: 1 = cache as dynamic. */
    ages_result (AGES_CALL *get_dynamic_primitive_bits)(ages_plugin_ctx* ctx, ages_view out_words, uint32_t* out_count); /* READ */
    /* Marks rendered entries, ages unreferenced ones, rolls HZB metadata. */
    ages_result (AGES_CALL *end_frame)(ages_plugin_ctx* ctx);

    /* GPU readback of an earlier frame (latency of a few frames is expected). */
    ages_result (AGES_CALL *submit_feedback)(ages_plugin_ctx* ctx, const ages_vsm_gpu_feedback* feedback);
    ages_result (AGES_CALL *get_stats)(ages_plugin_ctx* ctx, ages_vsm_stats* out);                                  /* READ */
    /* Forget all cached pages next frame (e.g. the host recreated the pool). */
    ages_result (AGES_CALL *invalidate_all)(ages_plugin_ctx* ctx);
    /* Human-readable dump of lights, entries and casters for editor tools. */
    ages_result (AGES_CALL *debug_dump)(ages_plugin_ctx* ctx, const ages_writer* out);                               /* READ */
} ages_vsm_api;
#define AGES_VSM_API_FUNCTION_COUNT 31u
AGES_ASSERT_SIZE(ages_vsm_api, 8 + 8 * AGES_VSM_API_FUNCTION_COUNT);

/* query() keys answered by this library (ages_plugin_desc.query):
 *   "gpu_format"                AGES_VSM_GPU_FORMAT
 *   "projection_record_size"    AGES_VSM_PROJECTION_RECORD_SIZE
 *   "frame_constant_words"      AGES_VSM_FRAME_CONSTANT_WORDS
 *   "max_full_shadow_maps"      limit from max_texture_dim
 *   "max_single_page_maps"      AGES_VSM_MAX_SINGLE_PAGE_MAPS
 *   "max_clipmap_levels"        32
 * Capabilities: AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT. */

AGES_END_C

#endif /* AGES_VSM_H */
