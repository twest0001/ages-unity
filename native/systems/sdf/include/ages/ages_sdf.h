/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_sdf.h - distance fields: per-mesh sparse signed distance fields (bake,
 * asset blob, queries) and the camera-centred global distance field (brick
 * atlas and clipmap planning for a GPU the host owns). Public C API of the "sdf"
 * system library. Design: docs/systems/sdf/DESIGN.md.
 *
 * This header is our own code. The library behind it contains code derived from
 * Unreal Engine 5.9 under the Unreal Engine EULA (native/systems/sdf/epic/).
 *
 * Engine-neutral. Distance fields have no up direction. Distances are host
 * units. Triangle (a, b, c) faces along cross(b - a, c - a) unless
 * AGES_SDF_BAKE_FRONT_AC_AB is set. Distance is negative inside.
 *
 * ---- Threading (docs/ARCHITECTURE.md section 4) ----------------------------
 *   ANY    no shared state.
 *   MAIN   never concurrent with any other call into this system, except bake_*.
 *   OBJECT (bake_*) reads and writes only the bake it names; concurrent with
 *          every call that does not name the same bake. bake_begin and
 *          bake_destroy are also never concurrent with each other.
 *   RANGE  job-safe over a disjoint index range.
 *   READ   concurrent with READ and RANGE.
 * Results never depend on how ranges are split.
 */
#ifndef AGES_SDF_H
#define AGES_SDF_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_SDF_API_MAJOR 1u
#define AGES_SDF_API_MINOR 0u
#define AGES_SDF_STATE_SCHEMA 1u

/* System-specific results. */
#define AGES_SDF_ERR_INCOMPLETE -100 /* bake_finish before every brick ran */
#define AGES_SDF_ERR_TOO_LARGE  -101 /* a limit below would be exceeded */
#define AGES_SDF_ERR_ATLAS_FULL -102 /* the always-resident mips do not fit the atlas */

/* ---- mesh distance field layout -------------------------------------------- */
#define AGES_SDF_BRICK_SIZE 8u          /* stored voxels per brick edge */
#define AGES_SDF_UNIQUE_BRICK_SIZE 7u   /* unique voxels per brick edge */
#define AGES_SDF_BRICK_BYTES 512u       /* 8 * 8 * 8, one byte per voxel */
#define AGES_SDF_OBJECT_BORDER 1u       /* voxels */
#define AGES_SDF_BAND_VOXELS 4u
#define AGES_SDF_NUM_MIPS 3u            /* mip 0 is the finest; the last is always resident */
#define AGES_SDF_MAX_INDIRECTION 1024u  /* bricks per axis */
#define AGES_SDF_INVALID_BRICK 0xFFFFFFFFu

/* ---- global distance field layout ------------------------------------------ */
#define AGES_SDF_PAGE_SIZE 8u           /* stored voxels per page edge */
#define AGES_SDF_UNIQUE_PAGE_SIZE 7u
#define AGES_SDF_ATLAS_PAGES_XY 128u
#define AGES_SDF_INFLUENCE_VOXELS 4u
#define AGES_SDF_MAX_CLIPMAPS 6u
#define AGES_SDF_INVALID_PAGE 0xFFFFFFFFu

/* ---- limits (also answered by desc->query under the lower-case names) ------- */
#define AGES_SDF_MAX_SCENES 16u
#define AGES_SDF_MAX_VIEWS 8u
#define AGES_SDF_MAX_BAKES 64u
#define AGES_SDF_MAX_MESHES 65536u
#define AGES_SDF_MAX_INSTANCES 1048576u
#define AGES_SDF_MAX_TRIANGLES 16777216u

AGES_DEFINE_HANDLE(ages_sdf_scene);
AGES_DEFINE_HANDLE(ages_sdf_mesh);
AGES_DEFINE_HANDLE(ages_sdf_instance);
AGES_DEFINE_HANDLE(ages_sdf_view);
AGES_DEFINE_HANDLE(ages_sdf_bake);

/* ---- asset blob -------------------------------------------------------------
 * Little-endian, 8-byte aligned, no pointers:
 *   ages_sdf_asset_header, mip_count x ages_sdf_asset_mip, then per mip its
 *   indirection table (uint32 per brick cell, x fastest, then y, then z;
 *   AGES_SDF_INVALID_BRICK = not stored, every voxel at the maximum distance)
 *   and its bricks (AGES_SDF_BRICK_BYTES each, same voxel order).
 * "Volume space" is mesh-local space times local_to_volume_scale, centred on the
 * bounds centre, so it lies in [-1, 1]. A voxel byte v decodes to the volume-space
 * distance (v / 255) * encode_scale + encode_bias. The blob is untrusted input.
 */
#define AGES_SDF_ASSET_MAGIC AGES_FOURCC('A', 'S', 'D', 'F')
#define AGES_SDF_ASSET_VERSION 1u
#define AGES_SDF_ASSET_MOSTLY_TWO_SIDED 1u

typedef struct ages_sdf_asset_header {
    uint32_t magic;                 /* AGES_SDF_ASSET_MAGIC */
    uint32_t version;               /* AGES_SDF_ASSET_VERSION */
    uint64_t total_size;            /* bytes, including this header */
    uint32_t crc32;                 /* IEEE CRC-32 of every byte after this header */
    uint32_t flags;                 /* AGES_SDF_ASSET_* */
    uint32_t mip_count;             /* AGES_SDF_NUM_MIPS */
    uint32_t _pad0;
    float bounds_min[3];            /* padded mesh-local bounds, host units */
    float local_to_volume_scale;    /* 1 / largest half extent of the bounds */
    float bounds_max[3];
    float meters_per_unit;          /* of the host that baked it */
} ages_sdf_asset_header;
AGES_ASSERT_SIZE(ages_sdf_asset_header, 64);

typedef struct ages_sdf_asset_mip {
    int32_t dims[3];                /* bricks per axis */
    uint32_t brick_count;           /* stored bricks */
    float volume_to_indirection_scale[3]; /* indirection position = volume position * scale + add, in bricks */
    float encode_scale;
    float volume_to_indirection_add[3];
    float encode_bias;
    uint64_t indirection_offset;    /* bytes from the start of the blob */
    uint64_t brick_offset;          /* bytes from the start of the blob */
} ages_sdf_asset_mip;
AGES_ASSERT_SIZE(ages_sdf_asset_mip, 64);

/* ---- baking ------------------------------------------------------------------ */
#define AGES_SDF_BAKE_TWO_SIDED 1u    /* treat every triangle as two sided */
#define AGES_SDF_BAKE_FRONT_AC_AB 2u  /* front faces along cross(c - a, b - a) */

#define AGES_SDF_TRIANGLE_TWO_SIDED 1u

typedef struct ages_sdf_bake_settings {
    uint32_t size; uint32_t version;  /* AGES_SDF_BAKE_SETTINGS_VERSION */
    float voxels_per_unit;            /* default: 20 per metre */
    float resolution_scale;           /* default 1; multiplies voxels_per_unit */
    uint32_t max_resolution;          /* default 256; halved while resolution_scale <= 1 */
    uint32_t flags;                   /* AGES_SDF_BAKE_* */
    float min_half_extent;            /* host units; bounds are at least this thick (default 1 cm) */
    uint32_t _pad0;
} ages_sdf_bake_settings;
#define AGES_SDF_BAKE_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_bake_settings, 32);

typedef struct ages_sdf_mesh_input {
    uint32_t size; uint32_t version;  /* AGES_SDF_MESH_INPUT_VERSION */
    ages_cview positions;             /* ages_vec3, mesh-local host units */
    ages_cview indices;               /* uint32, 3 per triangle (count = indices) */
    ages_cview triangle_flags;        /* optional uint8 per triangle, AGES_SDF_TRIANGLE_* */
} ages_sdf_mesh_input;
#define AGES_SDF_MESH_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_mesh_input, 80);

typedef struct ages_sdf_bake_info {
    uint32_t size; uint32_t version;  /* set by the caller: AGES_SDF_BAKE_INFO_VERSION */
    int32_t mip_dims[9];              /* bricks per axis: mip * 3 + axis */
    uint32_t mip_cells[3];            /* brick cells per mip; bake_run indexes mip 0, then 1, then 2 */
    uint32_t total_cells;             /* the bake_run range */
    uint32_t triangle_count;          /* after degenerate triangles are dropped */
    uint64_t blob_size_max;
} ages_sdf_bake_info;
#define AGES_SDF_BAKE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_bake_info, 72);

typedef struct ages_sdf_mesh_info {
    uint32_t size; uint32_t version;  /* set by the caller: AGES_SDF_MESH_INFO_VERSION */
    float bounds_min[3];
    float bounds_max[3];
    uint32_t flags;                   /* AGES_SDF_ASSET_* */
    uint32_t mip_count;
    int32_t mip_dims[9];
    uint32_t mip_bricks[3];
    uint64_t blob_size;
} ages_sdf_mesh_info;
#define AGES_SDF_MESH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_mesh_info, 96);

/* ---- scene ------------------------------------------------------------------- */
typedef struct ages_sdf_scene_desc {
    uint32_t size; uint32_t version;  /* AGES_SDF_SCENE_DESC_VERSION */
    uint32_t max_instances;           /* 0 = 65536 */
    uint32_t reserved0;
    float grid_cell_size;             /* reserved, 0 (the instance tree needs no cell size) */
    uint32_t flags;                   /* 0 */
} ages_sdf_scene_desc;
#define AGES_SDF_SCENE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_scene_desc, 24);

#define AGES_SDF_INSTANCE_STATIC 1u    /* goes in the mostly-static cache layer */
#define AGES_SDF_INSTANCE_NO_SHADOW 2u
#define AGES_SDF_INSTANCE_NO_AO 4u

/* Array element: no header, versioned by the API minor version. */
typedef struct ages_sdf_instance_desc {
    ages_transform transform;         /* mesh-local to world; non-uniform scale allowed, shear is not */
    ages_sdf_mesh mesh;
    uint32_t flags;                   /* AGES_SDF_INSTANCE_* */
    float self_shadow_bias;           /* host units */
    uint64_t user_data;
} ages_sdf_instance_desc;
AGES_ASSERT_SIZE(ages_sdf_instance_desc, 72);

/* ---- CPU queries -------------------------------------------------------------- */
typedef struct ages_sdf_distance_result {
    float distance;                   /* to the nearest surface, clamped to max_distance */
    float gradient[3];                /* unit, away from the surface; 0 when clamped */
    ages_sdf_instance instance;       /* nearest instance, 0 when clamped */
} ages_sdf_distance_result;
AGES_ASSERT_SIZE(ages_sdf_distance_result, 24);

typedef struct ages_sdf_ray {
    float origin[3];
    float max_t;                      /* host units */
    float direction[3];               /* unit */
    float radius;                     /* 0 = a line; > 0 = sphere cast */
} ages_sdf_ray;
AGES_ASSERT_SIZE(ages_sdf_ray, 32);

typedef struct ages_sdf_ray_hit {
    float t;                          /* max_t on a miss */
    uint32_t hit;                     /* 0 or 1 */
    float normal[3];
    uint32_t steps;
    ages_sdf_instance instance;
} ages_sdf_ray_hit;
AGES_ASSERT_SIZE(ages_sdf_ray_hit, 32);

/* ---- view: atlas and clipmap planning ------------------------------------------ */
#define AGES_SDF_VIEW_NO_STATIC_CACHE 1u /* one cache layer instead of mostly-static + full */

typedef struct ages_sdf_view_desc {
    uint32_t size; uint32_t version;  /* AGES_SDF_VIEW_DESC_VERSION */
    uint32_t clipmap_count;           /* default 4; 0 = no global field */
    uint32_t clipmap_resolution;      /* default 128, rounded up to a multiple of 28 */
    float view_distance;              /* half extent of the outer clipmap, host units; default 200 m */
    float distance_exponent;          /* extent ratio between clipmaps; default 2 */
    float occupancy;                  /* page atlas size as a fraction of the page table; default 0.3 */
    uint32_t updates_per_frame;       /* clipmaps recomposited per frame; default 2 */
    uint32_t upload_budget_bytes;     /* brick bytes per frame; default 8 MiB */
    uint32_t atlas_bricks_xy;         /* default 128 (1024 texels) */
    uint32_t atlas_max_bricks_z;      /* default 32 */
    uint32_t flags;                   /* AGES_SDF_VIEW_* */
} ages_sdf_view_desc;
#define AGES_SDF_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_view_desc, 48);

/* GPU resources the host creates; constant until view_destroy. */
typedef struct ages_sdf_view_resources {
    uint32_t size; uint32_t version;  /* set by the caller: AGES_SDF_VIEW_RESOURCES_VERSION */
    uint32_t brick_atlas_texels[3];   /* R8 unorm 3D */
    uint32_t page_atlas_texels[3];    /* R8 unorm 3D */
    uint32_t page_table_texels[3];    /* R32 uint 3D; z = pages per edge * clipmaps * cache layers */
    uint32_t mip_texels[3];           /* R8 unorm 3D, coarse global field */
    uint32_t max_pages;
    uint32_t indirection_words;       /* uint32 buffer */
    uint32_t max_objects;             /* ages_sdf_gpu_object buffer */
    uint32_t max_asset_mips;          /* ages_sdf_gpu_asset_mip buffer */
} ages_sdf_view_resources;
#define AGES_SDF_VIEW_RESOURCES_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_view_resources, 72);

/* ---- GPU records (shared byte for byte with HLSL; only 16-byte groups) -------- */
typedef struct ages_sdf_f4 { float x, y, z, w; } ages_sdf_f4;
typedef struct ages_sdf_u4 { uint32_t x, y, z, w; } ages_sdf_u4;
AGES_ASSERT_SIZE(ages_sdf_f4, 16);
AGES_ASSERT_SIZE(ages_sdf_u4, 16);

/* Affine rows: out[i] = dot(row[i].xyz, p) + row[i].w. */
typedef struct ages_sdf_gpu_object {
    ages_sdf_f4 world_to_volume[3];
    ages_sdf_f4 volume_to_world[3];
    ages_sdf_f4 volume_extent_bias;   /* xyz volume-space half extent, w surface bias */
    ages_sdf_f4 volume_scale;         /* xyz volume-to-world scale per axis, w the smallest of them */
    ages_sdf_u4 info;                 /* x asset mip base, y resident mip count, z AGES_SDF_INSTANCE_*, w self shadow bias (float bits) */
} ages_sdf_gpu_object;
AGES_ASSERT_SIZE(ages_sdf_gpu_object, 144);

typedef struct ages_sdf_gpu_asset_mip {
    ages_sdf_u4 dims_offset;          /* xyz bricks per axis, w offset into the indirection buffer */
    ages_sdf_f4 scale;                /* xyz volume_to_indirection_scale, w encode_scale */
    ages_sdf_f4 add;                  /* xyz volume_to_indirection_add, w encode_bias */
} ages_sdf_gpu_asset_mip;
AGES_ASSERT_SIZE(ages_sdf_gpu_asset_mip, 48);

typedef struct ages_sdf_gpu_constants {
    ages_sdf_u4 counts;               /* x objects, y clipmaps, z max pages, w frame index */
    ages_sdf_u4 brick_atlas;          /* xyz size in bricks, w cache layers */
    ages_sdf_f4 brick_atlas_inv_texels; /* xyz, w 0 */
    ages_sdf_u4 page_atlas;           /* xyz size in pages, w pages per clipmap edge */
    ages_sdf_f4 page_atlas_inv_texels;  /* xyz, w 0 */
    ages_sdf_f4 view_origin;          /* xyz camera position, w 0 */
    ages_sdf_f4 clipmap_center_extent[AGES_SDF_MAX_CLIPMAPS]; /* xyz centre, w half extent */
    ages_sdf_f4 clipmap_uv_add_mul[AGES_SDF_MAX_CLIPMAPS];    /* uv = frac(p * w + xyz) */
    ages_sdf_f4 clipmap_misc[AGES_SDF_MAX_CLIPMAPS];          /* x voxel size, y influence radius, z valid, w 0 */
} ages_sdf_gpu_constants;
AGES_ASSERT_SIZE(ages_sdf_gpu_constants, 384);

/* ---- per-frame upload records ------------------------------------------------- */
typedef struct ages_sdf_brick_upload {
    uint32_t atlas_brick;             /* x | y << 10 | z << 20, in bricks */
    uint32_t data_offset;             /* bytes into the brick data buffer */
} ages_sdf_brick_upload;
AGES_ASSERT_SIZE(ages_sdf_brick_upload, 8);

typedef struct ages_sdf_word_write {
    uint32_t offset;                  /* word index (indirection buffer, or x + n * (y + n * z) of the page table) */
    uint32_t value;
} ages_sdf_word_write;
AGES_ASSERT_SIZE(ages_sdf_word_write, 8);

typedef struct ages_sdf_page_job {
    uint32_t page_index;              /* in the page atlas */
    uint32_t page_coord;              /* x | y << 10 | z << 20, from the clipmap's lowest page */
    uint32_t clipmap;
    uint32_t layer;                   /* 0 mostly static, 1 full */
    uint32_t object_offset;           /* into the page object list */
    uint32_t object_count;
    uint32_t parent_page;             /* layer 1: static page to start from, or AGES_SDF_INVALID_PAGE */
    uint32_t _pad0;
} ages_sdf_page_job;
AGES_ASSERT_SIZE(ages_sdf_page_job, 32);

typedef struct ages_sdf_frame_input {
    uint32_t size; uint32_t version;  /* AGES_SDF_FRAME_INPUT_VERSION */
    float camera_position[3];
    uint32_t flags;                   /* AGES_SDF_FRAME_* */
} ages_sdf_frame_input;
#define AGES_SDF_FRAME_INPUT_VERSION 1u
#define AGES_SDF_FRAME_FULL_UPDATE 1u /* recomposite every clipmap now (camera cut) */
AGES_ASSERT_SIZE(ages_sdf_frame_input, 24);

typedef struct ages_sdf_frame_counts {
    uint32_t size; uint32_t version;  /* set by the caller: AGES_SDF_FRAME_COUNTS_VERSION */
    uint32_t objects;
    uint32_t asset_mips;
    uint32_t indirection_writes;
    uint32_t brick_uploads;           /* brick data bytes = brick_uploads * AGES_SDF_BRICK_BYTES */
    uint32_t page_table_writes;
    uint32_t page_jobs;
    uint32_t page_objects;
    uint32_t clipmap_mask;            /* clipmaps updated this frame (their coarse mip needs propagating) */
} ages_sdf_frame_counts;
#define AGES_SDF_FRAME_COUNTS_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_frame_counts, 40);

/* Caller-owned, each at least as long as ages_sdf_frame_counts says. */
typedef struct ages_sdf_frame_buffers {
    uint32_t size; uint32_t version;  /* AGES_SDF_FRAME_BUFFERS_VERSION */
    ages_view objects;                /* ages_sdf_gpu_object */
    ages_view asset_mips;             /* ages_sdf_gpu_asset_mip */
    ages_view indirection_writes;     /* ages_sdf_word_write */
    ages_view brick_uploads;          /* ages_sdf_brick_upload */
    ages_view brick_data;             /* bytes (stride 1) */
    ages_view page_table_writes;      /* ages_sdf_word_write */
    ages_view page_jobs;              /* ages_sdf_page_job */
    ages_view page_objects;           /* uint32 object index */
} ages_sdf_frame_buffers;
#define AGES_SDF_FRAME_BUFFERS_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_frame_buffers, 200);

typedef struct ages_sdf_view_stats {
    uint32_t size; uint32_t version;  /* set by the caller: AGES_SDF_VIEW_STATS_VERSION */
    uint32_t bricks_used;
    uint32_t bricks_capacity;
    uint32_t pages_used;
    uint32_t pages_capacity;
    uint32_t pending_brick_uploads;
    uint32_t failed_page_allocations;
    uint32_t meshes_at_mip[3];        /* meshes whose finest resident mip is 0, 1, 2 */
    uint32_t frame_index;
} ages_sdf_view_stats;
#define AGES_SDF_VIEW_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_sdf_view_stats, 48);

/* ---- function table ------------------------------------------------------------ */
typedef struct ages_sdf_api {
    uint32_t size; uint32_t version;  /* sizeof(ages_sdf_api), AGES_SDF_API_MINOR */

    /* ANY: the caller sets size and version. */
    ages_result (AGES_CALL *default_bake_settings)(ages_plugin_ctx* ctx, ages_sdf_bake_settings* out);
    ages_result (AGES_CALL *default_view_desc)(ages_plugin_ctx* ctx, ages_sdf_view_desc* out);

    /* OBJECT: copies the mesh, builds its acceleration structure, sizes the mips.
     * AGES_ERR_INVALID_ARG for no triangles, bad indices or non-finite positions. */
    ages_result (AGES_CALL *bake_begin)(ages_plugin_ctx* ctx, const ages_sdf_mesh_input* mesh,
                                        const ages_sdf_bake_settings* settings, ages_sdf_bake* out_bake);
    /* READ */
    ages_result (AGES_CALL *bake_info)(ages_plugin_ctx* ctx, ages_sdf_bake bake, ages_sdf_bake_info* out);
    /* RANGE over brick cells [first, first + count) of ages_sdf_bake_info.total_cells.
     * Uses no host callback. */
    ages_result (AGES_CALL *bake_run)(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint32_t first, uint32_t count);
    /* OBJECT: assembles the blob once every cell ran. */
    ages_result (AGES_CALL *bake_finish)(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint64_t* out_blob_size);
    /* OBJECT: copies the blob; `out_blob` is a byte view (stride 1). */
    ages_result (AGES_CALL *bake_read)(ages_plugin_ctx* ctx, ages_sdf_bake bake, const ages_view* out_blob);
    /* OBJECT: also cancels an unfinished bake (after its jobs have completed). */
    ages_result (AGES_CALL *bake_destroy)(ages_plugin_ctx* ctx, ages_sdf_bake bake);

    /* MAIN */
    ages_result (AGES_CALL *scene_create)(ages_plugin_ctx* ctx, const ages_sdf_scene_desc* desc, ages_sdf_scene* out_scene);
    /* MAIN: destroys its instances and views. */
    ages_result (AGES_CALL *scene_destroy)(ages_plugin_ctx* ctx, ages_sdf_scene scene);

    /* Meshes belong to the context, under ids the host chooses (non-zero), and any
     * scene may use them. They are not in the state blob: register them again,
     * under the same ids, into a new image before its state_load. */
    /* MAIN: validates and copies a blob. AGES_ERR_STATE when the id is registered. */
    ages_result (AGES_CALL *mesh_register)(ages_plugin_ctx* ctx, ages_sdf_mesh mesh, const ages_cview* blob);
    /* MAIN: AGES_ERR_STATE while an instance of any scene uses it. Commits every
     * scene's pending changes (as scene_commit) before dropping the mesh. */
    ages_result (AGES_CALL *mesh_release)(ages_plugin_ctx* ctx, ages_sdf_mesh mesh);
    /* READ */
    ages_result (AGES_CALL *mesh_info)(ages_plugin_ctx* ctx, ages_sdf_mesh mesh,
                                       ages_sdf_mesh_info* out);

    /* MAIN: all or nothing. */
    ages_result (AGES_CALL *instances_create)(ages_plugin_ctx* ctx, ages_sdf_scene scene,
                                              const ages_sdf_instance_desc* descs, uint32_t count,
                                              ages_sdf_instance* out_instances);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_destroy)(ages_plugin_ctx* ctx, ages_sdf_scene scene,
                                               const ages_sdf_instance* instances, uint32_t count);
    ages_result (AGES_CALL *instances_update)(ages_plugin_ctx* ctx, ages_sdf_scene scene,
                                              const ages_sdf_instance* instances,
                                              const ages_sdf_instance_desc* descs, uint32_t count);
    /* MAIN: rebuilds the instance tree and records changed regions. Queries and
     * view_prepare see the scene as of the last commit. */
    ages_result (AGES_CALL *scene_commit)(ages_plugin_ctx* ctx, ages_sdf_scene scene);

    /* RANGE: points and out are whole arrays; only [first, first + count) is used. */
    ages_result (AGES_CALL *query_distance)(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_vec3* points,
                                            float max_distance, ages_sdf_distance_result* out,
                                            uint32_t first, uint32_t count);
    /* RANGE: sphere trace. */
    ages_result (AGES_CALL *query_rays)(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_ray* rays,
                                        ages_sdf_ray_hit* out, uint32_t first, uint32_t count);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_view_desc* desc,
                                         ages_sdf_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view);
    /* READ */
    ages_result (AGES_CALL *view_resources)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                            ages_sdf_view_resources* out);
    /* MAIN: the host lost its GPU resources; everything is uploaded again. */
    ages_result (AGES_CALL *view_invalidate)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view);
    /* MAIN: plans one frame. Preparing again before view_write replaces the plan. */
    ages_result (AGES_CALL *view_prepare)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                          const ages_sdf_frame_input* input, ages_sdf_frame_counts* out_counts);
    /* MAIN: writes the planned frame and commits it. AGES_ERR_STATE without a
     * plan or after a scene_commit since view_prepare; AGES_ERR_BUFFER_TOO_SMALL
     * leaves the plan in place. */
    ages_result (AGES_CALL *view_write)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                        const ages_sdf_frame_buffers* buffers,
                                        ages_sdf_gpu_constants* out_constants);
    /* READ */
    ages_result (AGES_CALL *view_stats)(ages_plugin_ctx* ctx, ages_sdf_scene scene, ages_sdf_view view,
                                        ages_sdf_view_stats* out);
} ages_sdf_api;

AGES_END_C

#endif /* AGES_SDF_H */
