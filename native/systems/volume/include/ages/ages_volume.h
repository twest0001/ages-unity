/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_volume.h - sparse volume textures and ray-marched volumes. Public C API of
 * the "volume" system library (docs/systems/volume/DESIGN.md).
 *
 * The library is the CPU half only: it cooks sparse volumes, decides which tiles
 * are resident, owns the contents of the page table, culls and sorts instances
 * and plans the lighting cache. The engine owns every GPU resource and file.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - World positions, transforms and directions are in the host's space and
 *     units (ages_host_api.space). Asset-local data is in metres (suffix _m);
 *     the library converts with space->meters_per_unit.
 *   - "Camera-relative" = world position minus the current camera position.
 *   - Matrices are float[16], column-major, column vectors, in the host GPU's
 *     clip convention (AGES_VOLUME_CLIP_*).
 *   - Colours are linear Rec.709. Extinction is per metre.
 *
 * Threading: MAIN = never concurrent with any other call into this system;
 * READ = concurrent with other READ calls; ANY = pure. There are no RANGE entry
 * points. Every function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_VOLUME_H
#define AGES_VOLUME_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_VOLUME_API_MAJOR 1u
#define AGES_VOLUME_API_MINOR 0u
#define AGES_VOLUME_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_VOLUME_MAX_WORLDS 8u            /* "max_worlds" */
#define AGES_VOLUME_MAX_POOLS 4u             /* "max_pools", per world */
#define AGES_VOLUME_MAX_INSTANCES 1024u      /* "max_instances", per world */
#define AGES_VOLUME_MAX_VIEWS 16u            /* "max_views", per world */
#define AGES_VOLUME_MAX_ASSETS 1024u         /* "max_assets", per context */
#define AGES_VOLUME_MAX_BUILDERS 4u
#define AGES_VOLUME_MAX_LOCAL_LIGHTS 32u
#define AGES_VOLUME_MAX_RESOLUTION 2048u     /* voxels per axis */
#define AGES_VOLUME_MAX_FRAMES 4096u
#define AGES_VOLUME_MAX_MIPS 8u
#define AGES_VOLUME_MAX_POOL_TILES 255u      /* per axis; the page entry has 8 bits */

#define AGES_VOLUME_TILE_RES 16u             /* voxels per tile axis */
#define AGES_VOLUME_TILE_BORDER 1u
#define AGES_VOLUME_TILE_STORED 18u          /* TILE_RES + 2 * TILE_BORDER */

/* System error codes. */
#define AGES_VOLUME_ERR_POOL_FULL        -100 /* pinned tiles do not fit */
#define AGES_VOLUME_ERR_PAGE_BUFFER_FULL -101

AGES_DEFINE_HANDLE(ages_volume_world);
AGES_DEFINE_HANDLE(ages_volume_pool);
AGES_DEFINE_HANDLE(ages_volume_instance);
AGES_DEFINE_HANDLE(ages_volume_view);
AGES_DEFINE_HANDLE(ages_volume_builder);

/* ---- voxel formats and channel semantics --------------------------------- */
#define AGES_VOLUME_FORMAT_NONE    0
#define AGES_VOLUME_FORMAT_UNORM8  1
#define AGES_VOLUME_FORMAT_FLOAT16 2
#define AGES_VOLUME_FORMAT_FLOAT32 3

#define AGES_VOLUME_TEXTURE_A 0u
#define AGES_VOLUME_TEXTURE_B 1u

/* Index into a semantic[] map. An entry is 0 when absent, otherwise
 * 1 + (texture * 4 + channel). */
#define AGES_VOLUME_SEMANTIC_DENSITY     0
#define AGES_VOLUME_SEMANTIC_TEMPERATURE 1
#define AGES_VOLUME_SEMANTIC_EMISSION    2
#define AGES_VOLUME_SEMANTIC_COLOR_R     3
#define AGES_VOLUME_SEMANTIC_COLOR_G     4
#define AGES_VOLUME_SEMANTIC_COLOR_B     5
#define AGES_VOLUME_SEMANTIC_COUNT       8

/* ---- cooked file ("AVOL"), little-endian ---------------------------------
 * [header][frame table][page tables][tile directories] = metadata prefix,
 * then tile payloads. All offsets are from the start of the file.
 *
 * Mip m has ceil(voxels / 2^m) voxels per axis (at least 1) and
 * ceil(that / TILE_RES) pages per axis. mip_count is the first count at which the
 * coarsest mip is a single page. A page table is one uint32 per page, x fastest:
 * 0 = empty (the fallback values), otherwise 1 + index into the frame's tile
 * directory. A tile payload is TILE_STORED^3 voxels of texture A followed by the
 * same of texture B, x fastest, tightly packed. */
#define AGES_VOLUME_FILE_MAGIC AGES_FOURCC('A', 'V', 'O', 'L')
#define AGES_VOLUME_FILE_VERSION 1u

typedef struct ages_volume_file_header {
    uint32_t magic;              /* AGES_VOLUME_FILE_MAGIC */
    uint32_t version;            /* AGES_VOLUME_FILE_VERSION */
    uint32_t header_bytes;       /* 256 */
    uint32_t flags;              /* reserved, 0 */
    uint64_t metadata_bytes;     /* length of the metadata prefix */
    uint64_t file_bytes;
    uint64_t content_hash;       /* FNV-1a 64 over bytes [header_bytes, file_bytes) */
    uint32_t voxels[3];
    uint32_t mip_count;
    uint32_t frame_count;
    float    frames_per_second;
    float    voxel_size_m;
    float    origin_m[3];        /* asset-local position of the grid's corner */
    int32_t  format_a;           /* AGES_VOLUME_FORMAT_* */
    int32_t  format_b;
    uint32_t channels_a;         /* 0 (format NONE) or 1..4 */
    uint32_t channels_b;
    uint32_t semantic[8];
    float    fallback_a[4];      /* value of voxels that are not stored */
    float    fallback_b[4];
    uint64_t frame_table_offset; /* frame_count x ages_volume_file_frame */
    uint32_t _reserved[22];
} ages_volume_file_header;
AGES_ASSERT_SIZE(ages_volume_file_header, 256);

typedef struct ages_volume_file_frame {
    uint64_t page_offset[8];     /* per mip; 0 beyond mip_count */
    uint64_t tile_table_offset;  /* tile_count x ages_volume_file_tile */
    uint32_t tile_count;
    float    max_density;
} ages_volume_file_frame;
AGES_ASSERT_SIZE(ages_volume_file_frame, 80);

typedef struct ages_volume_file_tile {
    uint32_t mip;
    uint32_t coord;              /* page x | y << 8 | z << 16 */
    uint64_t payload_offset;
    uint32_t payload_bytes;
    float    max_density;
} ages_volume_file_tile;
AGES_ASSERT_SIZE(ages_volume_file_tile, 24);

/* ---- page buffer entry (GPU) ---------------------------------------------
 * bits 0-7 slot x, 8-15 slot y, 16-23 slot z (in tiles), 24-27 mip of the tile
 * the slot holds (>= the entry's mip: coarse fallback), bit 31 resident.
 * 0 = empty or nothing resident. */
#define AGES_VOLUME_PAGE_RESIDENT 0x80000000u

typedef struct ages_volume_page_update { uint32_t index; uint32_t value; } ages_volume_page_update;
AGES_ASSERT_SIZE(ages_volume_page_update, 8);

/* ---- quality -------------------------------------------------------------- */
#define AGES_VOLUME_PRESET_DESKTOP   0
#define AGES_VOLUME_PRESET_LOW_END   1
#define AGES_VOLUME_PRESET_CINEMATIC 2

#define AGES_VOLUME_FEATURE_LIGHTING_CACHE (1u << 0)
#define AGES_VOLUME_FEATURE_LOCAL_LIGHTS   (1u << 1)
#define AGES_VOLUME_FEATURE_SCENE_SHADOWS  (1u << 2) /* M3 */
#define AGES_VOLUME_FEATURE_TEMPORAL       (1u << 3) /* M3 */
#define AGES_VOLUME_FEATURE_VOXEL_GRID     (1u << 4) /* M4 */

typedef struct ages_volume_quality {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_QUALITY_VERSION */
    uint32_t features;                   /* AGES_VOLUME_FEATURE_* */
    uint32_t resolution_divisor;         /* march target = viewport / this (1..4) */
    uint32_t max_march_steps;
    uint32_t max_shadow_steps;
    float    step_voxels;                /* march step in voxels of the sampled mip */
    float    shadow_step_voxels;
    uint32_t lighting_cache_divisor;     /* cache voxels = volume voxels / this */
    uint32_t lighting_cache_voxel_budget;/* voxels relit per frame */
    uint32_t lighting_cache_atlas_dim;   /* cubic atlas edge, texels */
    uint32_t max_local_lights;
    uint32_t max_instances_per_view;
    uint32_t max_requests_per_frame;
    uint64_t max_pending_bytes;
    float    mip_bias;
    float    min_transmittance;          /* a ray stops below this */
    uint32_t _reserved[14];
} ages_volume_quality;
#define AGES_VOLUME_QUALITY_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_quality, 128);

/* ---- builder -------------------------------------------------------------- */
typedef struct ages_volume_builder_desc {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_BUILDER_DESC_VERSION */
    uint32_t voxels[3];                  /* 1..AGES_VOLUME_MAX_RESOLUTION */
    uint32_t frame_count;                /* 1..AGES_VOLUME_MAX_FRAMES */
    float    frames_per_second;
    float    voxel_size_m;
    float    origin_m[3];
    int32_t  format_a;
    int32_t  format_b;
    uint32_t channels_a;
    uint32_t channels_b;
    uint32_t semantic[8];
    float    fallback_a[4];
    float    fallback_b[4];
    float    empty_threshold;            /* a tile within this of the fallback is not stored */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _reserved[15];
} ages_volume_builder_desc;
#define AGES_VOLUME_BUILDER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_builder_desc, 192);

typedef struct ages_volume_box {
    uint32_t min[3];
    uint32_t dims[3];
} ages_volume_box;
AGES_ASSERT_SIZE(ages_volume_box, 24);

/* ---- assets --------------------------------------------------------------- */
typedef struct ages_volume_asset_info {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_ASSET_INFO_VERSION */
    uint64_t content_hash;
    uint32_t voxels[3];
    uint32_t mip_count;
    uint32_t frame_count;
    int32_t  format_a;
    int32_t  format_b;
    uint32_t channels_a;
    uint32_t channels_b;
    float    voxel_size_m;
    float    origin_m[3];
    float    max_density;
    uint32_t root_tile_count;            /* pinned tiles, all frames */
    uint32_t tile_count;                 /* all mips, all frames */
    uint64_t metadata_bytes;
    uint32_t semantic[8];
} ages_volume_asset_info;
#define AGES_VOLUME_ASSET_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_asset_info, 120);

/* ---- world and pools ------------------------------------------------------ */
typedef struct ages_volume_world_desc {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_WORLD_DESC_VERSION */
    uint32_t max_instances;
    uint32_t max_pools;
    uint32_t page_buffer_entries;        /* capacity of the host's page buffer */
    uint32_t flags;                      /* reserved, 0 */
} ages_volume_world_desc;
#define AGES_VOLUME_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_world_desc, 24);

typedef struct ages_volume_pool_desc {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_POOL_DESC_VERSION */
    int32_t  format_a;
    int32_t  format_b;
    uint32_t channels_a;
    uint32_t channels_b;
    uint32_t tiles[3];                   /* 1..AGES_VOLUME_MAX_POOL_TILES */
    uint32_t _pad0;
} ages_volume_pool_desc;
#define AGES_VOLUME_POOL_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_pool_desc, 40);

typedef struct ages_volume_pool_info {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_POOL_INFO_VERSION */
    uint32_t texture_voxels[3];          /* tiles * TILE_STORED */
    uint32_t slot_count;
    uint32_t used_slots;
    uint32_t pinned_slots;
    uint32_t bytes_per_tile_a;
    uint32_t bytes_per_tile_b;
    uint64_t total_bytes;
} ages_volume_pool_info;
#define AGES_VOLUME_POOL_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_pool_info, 48);

/* ---- instances and views -------------------------------------------------- */
#define AGES_VOLUME_INSTANCE_VISIBLE      (1u << 0)
#define AGES_VOLUME_INSTANCE_CAST_SHADOWS (1u << 1)
#define AGES_VOLUME_INSTANCE_FRAME_LOOP   (1u << 2) /* else frame clamps to the last */

typedef struct ages_volume_instance_desc {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_INSTANCE_DESC_VERSION */
    uint64_t asset_id;
    ages_transform transform;            /* asset-local (metres) -> host world; host units */
    float    density_scale;              /* extinction per metre = density * this */
    float    emission_scale;
    float    phase_g;                    /* Henyey-Greenstein, -0.99..0.99 */
    float    frame;                      /* fractional animation frame; the host advances it */
    float    albedo[3];
    float    temperature_scale;          /* kelvin = temperature * scale + bias */
    float    emission_color[3];
    float    temperature_bias;
    float    step_scale;                 /* multiplies quality.step_voxels */
    uint32_t flags;                      /* AGES_VOLUME_INSTANCE_* */
    int32_t  priority;                   /* higher wins streaming and instance caps */
    uint32_t _pad0;
} ages_volume_instance_desc;
#define AGES_VOLUME_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_instance_desc, 128);

typedef struct ages_volume_view_desc {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_VIEW_DESC_VERSION */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
} ages_volume_view_desc;
#define AGES_VOLUME_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_view_desc, 16);

#define AGES_VOLUME_LIGHT_DIRECTIONAL 0
#define AGES_VOLUME_LIGHT_POINT       1
#define AGES_VOLUME_LIGHT_SPOT        2

typedef struct ages_volume_light {
    int32_t  type;                       /* AGES_VOLUME_LIGHT_* */
    uint32_t flags;                      /* reserved, 0 */
    double   position[3];                /* host world; ignored for directional */
    float    direction[3];               /* directional: toward the light; spot: its axis */
    float    range;                      /* host units; point and spot */
    float    color[3];                   /* linear, intensity applied */
    float    source_radius;
    float    cos_inner;
    float    cos_outer;
    float    _pad0[2];
} ages_volume_light;
AGES_ASSERT_SIZE(ages_volume_light, 80);

/* ---- frame ---------------------------------------------------------------- */
#define AGES_VOLUME_CLIP_DEPTH_ZERO_TO_ONE (1u << 0)
#define AGES_VOLUME_CLIP_REVERSED_Z        (1u << 1)
#define AGES_VOLUME_CLIP_UV_Y_DOWN         (1u << 2)
#define AGES_VOLUME_CLIP_ORTHOGRAPHIC      (1u << 3)

#define AGES_VOLUME_FRAME_CAMERA_CUT (1u << 0)

typedef struct ages_volume_frame_input {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_FRAME_INPUT_VERSION */
    double   camera_position[3];
    ages_vec3 camera_forward;
    uint32_t clip_flags;                 /* AGES_VOLUME_CLIP_* */
    float    camera_relative_to_clip[16];/* without temporal-AA jitter */
    float    jitter_pixels[2];
    uint32_t viewport_width;
    uint32_t viewport_height;
    uint32_t frame_index;
    uint32_t flags;                      /* AGES_VOLUME_FRAME_* */
    float    delta_time;
    float    pre_exposure;
    float    near_plane;                 /* host units */
    uint32_t _pad0;
    ages_cview lights;                   /* ages_volume_light; read during the call */
} ages_volume_frame_input;
#define AGES_VOLUME_FRAME_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_frame_input, 176);

#define AGES_VOLUME_DIRTY_CACHE_LAYOUT  (1u << 0) /* cache regions moved: clear the atlas */
#define AGES_VOLUME_DIRTY_HISTORY       (1u << 1) /* discard temporal history */

typedef struct ages_volume_frame_output {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_FRAME_OUTPUT_VERSION */
    uint32_t instance_count;             /* records written, sorted front to back */
    uint32_t culled_count;
    uint32_t waiting_count;              /* visible but root tiles not resident */
    uint32_t light_count;
    uint32_t march_width;
    uint32_t march_height;
    uint32_t dirty;                      /* AGES_VOLUME_DIRTY_* */
    uint32_t cache_update_count;
} ages_volume_frame_output;
#define AGES_VOLUME_FRAME_OUTPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_frame_output, 40);

/* ---- GPU records ----------------------------------------------------------
 * Rows of four floats or uints only, so the C layout is the HLSL layout.
 * scripts/gen_volume_hlsl.py emits the HLSL twin from this file. */
typedef struct ages_volume_f4 { float x, y, z, w; } ages_volume_f4;
typedef struct ages_volume_u4 { uint32_t x, y, z, w; } ages_volume_u4;
typedef struct ages_volume_m4 { float m[16]; } ages_volume_m4;
AGES_ASSERT_SIZE(ages_volume_f4, 16);
AGES_ASSERT_SIZE(ages_volume_u4, 16);
AGES_ASSERT_SIZE(ages_volume_m4, 64);

typedef struct ages_volume_gpu_view {
    ages_volume_m4 cr_to_clip;
    ages_volume_m4 clip_to_cr;
    ages_volume_m4 prev_cr_to_clip;      /* re-based on this frame's camera */
    ages_volume_f4 viewport;             /* w, h, 1/w, 1/h */
    ages_volume_f4 march;                /* w, h, 1/w, 1/h of the march target */
    ages_volume_f4 jitter;               /* xy this frame, zw previous (pixels) */
    ages_volume_f4 exposure;             /* pre_exposure, 1/pre_exposure, near, world_to_m */
    ages_volume_f4 steps;                /* max march, max shadow, step voxels, shadow step voxels */
    ages_volume_f4 cache;                /* atlas dim, divisor, min transmittance, 0 */
    ages_volume_u4 counts;               /* instances, lights, frame index, clip flags */
} ages_volume_gpu_view;
AGES_ASSERT_SIZE(ages_volume_gpu_view, 304);

typedef struct ages_volume_gpu_light {
    ages_volume_f4 position_inv_range;   /* camera-relative */
    ages_volume_f4 direction_type;       /* w = AGES_VOLUME_LIGHT_* */
    ages_volume_f4 color_source_radius;
    ages_volume_f4 cone;                 /* cos_outer, 1/(cos_inner - cos_outer), 0, 0 */
} ages_volume_gpu_light;
AGES_ASSERT_SIZE(ages_volume_gpu_light, 64);

typedef struct ages_volume_gpu_instance {
    ages_volume_f4 world_to_voxel[3];    /* rows: camera-relative world -> mip 0 voxel */
    ages_volume_f4 voxel_to_world[3];    /* rows: its inverse */
    ages_volume_u4 voxels;               /* xyz mip 0 size, w mip_count */
    ages_volume_u4 page_base_a[2];       /* page buffer index of mips 0..7, frame floor */
    ages_volume_u4 page_base_b[2];       /* same for frame ceil */
    ages_volume_f4 fallback_a;
    ages_volume_f4 fallback_b;
    ages_volume_u4 mapping;              /* x semantic map (4 bits each), y pool index, z flags, w 0 */
    ages_volume_f4 density;              /* extinction per host unit, phase g, frame lerp, step scale */
    ages_volume_f4 albedo_temp_scale;
    ages_volume_f4 emission_temp_bias;
    ages_volume_f4 emission;             /* scale, max density, finest mip to sample, 0 */
    ages_volume_f4 cache_origin;         /* xyz atlas texel, w 1 if cached */
    ages_volume_f4 cache_size;           /* xyz texels */
} ages_volume_gpu_instance;
AGES_ASSERT_SIZE(ages_volume_gpu_instance, 320);

typedef struct ages_volume_gpu_cache_update {
    uint32_t instance_index;             /* into this frame's instance records */
    uint32_t slice_begin;                /* cache z slices to relight, [begin, end) */
    uint32_t slice_end;
    uint32_t flags;
} ages_volume_gpu_cache_update;
AGES_ASSERT_SIZE(ages_volume_gpu_cache_update, 16);

/* ---- streaming ------------------------------------------------------------ */
typedef struct ages_volume_load_request {
    uint64_t request_id;
    uint64_t asset_id;
    uint64_t file_offset;                /* tile payload: bytes_a then bytes_b */
    ages_volume_pool pool;
    uint32_t slot[3];                    /* atlas slot in tiles; texel = slot * TILE_STORED */
    uint32_t bytes_a;
    uint32_t bytes_b;
    uint32_t mip;
    uint32_t priority;                   /* higher first */
    uint32_t _pad0;
} ages_volume_load_request;
AGES_ASSERT_SIZE(ages_volume_load_request, 64);

typedef struct ages_volume_load_result {
    uint64_t request_id;
    int32_t  status;                     /* AGES_OK = uploaded; else the slot is freed */
    uint32_t _pad0;
} ages_volume_load_result;
AGES_ASSERT_SIZE(ages_volume_load_result, 16);

typedef struct ages_volume_stats {
    uint32_t size; uint32_t version;     /* AGES_VOLUME_STATS_VERSION */
    uint32_t instances;
    uint32_t views;
    uint32_t assets;
    uint32_t pools;
    uint32_t resident_tiles;
    uint32_t pending_requests;
    uint32_t evictions_last_update;
    uint32_t page_entries_used;
    uint64_t pending_bytes;
    uint64_t bytes_requested_total;
} ages_volume_stats;
#define AGES_VOLUME_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_volume_stats, 56);

/* ---- function table ------------------------------------------------------- */
typedef struct ages_volume_api {
    uint32_t size; uint32_t version; /* sizeof(ages_volume_api), AGES_VOLUME_API_MINOR */

    /* ANY: the caller sets out->size and out->version. */
    ages_result (AGES_CALL *quality_preset)(ages_plugin_ctx* ctx, int32_t preset, ages_volume_quality* out);

    /* MAIN: cooking. Builders are not part of the saved state. */
    ages_result (AGES_CALL *builder_create)(ages_plugin_ctx* ctx, const ages_volume_builder_desc* desc,
                                            ages_volume_builder* out_builder);
    ages_result (AGES_CALL *builder_destroy)(ages_plugin_ctx* ctx, ages_volume_builder builder);
    /* MAIN: `voxels` holds box->dims.x*y*z elements, x fastest, each the texture's
     * channel count of floats (converted to the texture's format). Voxels never
     * written keep the fallback value. */
    ages_result (AGES_CALL *builder_add_voxels)(ages_plugin_ctx* ctx, ages_volume_builder builder, uint32_t frame,
                                                uint32_t texture, const ages_volume_box* box, const ages_cview* voxels);
    /* MAIN: builds mips and writes the whole cooked file. */
    ages_result (AGES_CALL *builder_finish)(ages_plugin_ctx* ctx, ages_volume_builder builder, const ages_writer* out);

    /* MAIN: `metadata` is at least the file's metadata prefix, as bytes (stride 1).
     * It is validated and copied. Registering an id again replaces it only while
     * no instance uses it (else AGES_ERR_STATE). */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const ages_cview* metadata);
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* READ */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_volume_asset_info* out);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_volume_world_desc* desc,
                                          ages_volume_world* out_world);
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_volume_world world);
    ages_result (AGES_CALL *world_set_quality)(ages_plugin_ctx* ctx, ages_volume_world world,
                                               const ages_volume_quality* quality);
    ages_result (AGES_CALL *pool_create)(ages_plugin_ctx* ctx, ages_volume_world world, const ages_volume_pool_desc* desc,
                                         ages_volume_pool* out_pool);
    /* MAIN: AGES_ERR_STATE while instances use it. */
    ages_result (AGES_CALL *pool_destroy)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_pool pool);
    /* READ */
    ages_result (AGES_CALL *pool_info)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_pool pool,
                                       ages_volume_pool_info* out);

    /* MAIN: the pool is the first whose formats match the asset (AGES_ERR_UNSUPPORTED
     * if none); the asset's page ranges are reserved in the page buffer. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, ages_volume_world world,
                                             const ages_volume_instance_desc* desc, ages_volume_instance* out_instance);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_instance instance);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_update)(ages_plugin_ctx* ctx, ages_volume_world world,
                                              const ages_volume_instance* instances,
                                              const ages_volume_instance_desc* descs, uint32_t count);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_volume_world world, const ages_volume_view_desc* desc,
                                         ages_volume_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_view view);
    /* MAIN, once per view per frame. Culls and sorts instances, records tile
     * demand and plans lighting cache work. The output views hold
     * ages_volume_gpu_instance, ages_volume_gpu_light and
     * ages_volume_gpu_cache_update; each is filled up to its count. */
    ages_result (AGES_CALL *view_build_frame)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_view view,
                                              const ages_volume_frame_input* input, ages_volume_frame_output* out,
                                              ages_volume_gpu_view* out_view, const ages_view* out_instances,
                                              const ages_view* out_lights, const ages_view* out_cache_updates);

    /* MAIN: turns recorded demand into load requests (ages_volume_load_request),
     * reserving slots and evicting. Order per frame: DESIGN section 5. */
    ages_result (AGES_CALL *stream_update)(ages_plugin_ctx* ctx, ages_volume_world world, const ages_view* out_requests,
                                           uint32_t* out_count);
    /* MAIN: unknown request ids are skipped. */
    ages_result (AGES_CALL *stream_complete)(ages_plugin_ctx* ctx, ages_volume_world world,
                                             const ages_volume_load_result* results, uint32_t count);
    /* MAIN: writes up to out_updates->count ages_volume_page_update in order;
     * out_remaining is what a further call would return. */
    ages_result (AGES_CALL *collect_page_updates)(ages_plugin_ctx* ctx, ages_volume_world world,
                                                  const ages_view* out_updates, uint32_t* out_count,
                                                  uint32_t* out_remaining);
    /* READ */
    ages_result (AGES_CALL *stats)(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_stats* out);
} ages_volume_api;
AGES_ASSERT_SIZE(ages_volume_api, 8 + 24 * 8);

AGES_END_C

#endif /* AGES_VOLUME_H */
