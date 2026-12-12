/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_vt.h - runtime virtual texturing: very large textures over a world volume
 * whose pages are rendered on demand, cached in a fixed atlas and found through a
 * page table. Public C API of the "vt" system library
 * (docs/systems/vt/DESIGN.md).
 *
 * The library is the page planner only. It owns no GPU resource:
 *   in:  feedback words read back from the GPU, dirty boxes;
 *   out: pages to render (ages_vt_page), page-table writes
 *        (ages_vt_table_write) and one constant block per texture
 *        (ages_vt_gpu_texture, shared byte for byte with HLSL).
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions are in the host's space and units. A virtual texture's box is
 *     given by its own three axes (ages_vt_volume), so no axis convention is
 *     assumed anywhere.
 *   - There are no matrices. The engine builds a page's orthographic view from
 *     the vectors in ages_vt_page.
 *   - Page coordinates: (x, y) along (axis_u, axis_v). Level 0 is the finest;
 *     one level up halves the page count per axis.
 *   - A "virtual address" is the Morton code of (x, y) at level 0, x in the even
 *     bits.
 *
 * Frame order (DESIGN section 5.1): submit_feedback (0..n), then update, then the
 * engine renders every returned page and writes the page tables, then it draws
 * the scene. Pages are produced in the frame that asks for them.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls;
 *   ANY   pure function of its arguments.
 * There are no RANGE entry points.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * The caller sets size and version of every versioned struct it passes, outputs
 * included; default_quality, get_quality and describe_rvt fill theirs whole.
 */
#ifndef AGES_VT_H
#define AGES_VT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_VT_API_MAJOR 1u
#define AGES_VT_API_MINOR 0u
#define AGES_VT_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_VT_MAX_CONTEXTS 4u             /* "max_contexts" */
#define AGES_VT_MAX_TEXTURES 16u            /* "max_textures", per context: 4 bits of the feedback word */
#define AGES_VT_MAX_POOLS 8u                /* "max_pools", per context */
#define AGES_VT_MAX_LAYERS 3u
#define AGES_VT_MAX_SIZE_IN_PAGES 4096u     /* per axis */
#define AGES_VT_MAX_LEVELS 13u              /* page-table mips */
#define AGES_VT_MAX_POOL_WIDTH 256u         /* pool width in pages; 8-bit tile coordinates */
#define AGES_VT_MIN_TILE_SIZE 64u
#define AGES_VT_MAX_TILE_SIZE 1024u
#define AGES_VT_MAX_TILE_BORDER 8u
/* desc->query("gpu_layout") answers sizeof(ages_vt_gpu_texture) (128 at API 1.0);
 * a host refuses a library whose GPU layout differs from its compiled shaders. */

/* ---- feedback words ------------------------------------------------------ */
/* bits  0-11  page x at the requested level
 * bits 12-23  page y at the requested level
 * bits 24-27  requested level + AGES_VT_FEEDBACK_LEVEL_BIAS
 * bits 28-31  table id (ages_vt_texture_info.table_id)
 * AGES_VT_FEEDBACK_EMPTY marks a pixel that sampled no virtual texture. */
#define AGES_VT_FEEDBACK_EMPTY 0xFFFFFFFFu
#define AGES_VT_FEEDBACK_LEVEL_BIAS 3u

/* ---- page-table texel (32 bit) ------------------------------------------- */
/* level | pool_x << 4 | pool_y << 12.  0 = unmapped: pool slot 0 is never used. */

AGES_DEFINE_HANDLE(ages_vt);          /* one world's virtual textures and pools */
AGES_DEFINE_HANDLE(ages_vt_pool);     /* one physical atlas (all layers share slots) */
AGES_DEFINE_HANDLE(ages_vt_texture);  /* one virtual texture over a volume */

/* ---- enumerations -------------------------------------------------------- */

/* Contents of a virtual texture. Values 0..7 as UE 5.9's material types.
 * 4 and 5 (YCoCg layouts) are reserved: create fails with AGES_ERR_UNSUPPORTED. */
#define AGES_VT_MATERIAL_BASE_COLOR                  0u
#define AGES_VT_MATERIAL_MASK4                       1u
#define AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS 2u
#define AGES_VT_MATERIAL_BASE_COLOR_NORMAL_SPECULAR  3u
#define AGES_VT_MATERIAL_WORLD_HEIGHT                6u
#define AGES_VT_MATERIAL_DISPLACEMENT                7u

/* Atlas texel formats. */
#define AGES_VT_FORMAT_NONE  0u
#define AGES_VT_FORMAT_BGRA8 1u
#define AGES_VT_FORMAT_R16   2u
#define AGES_VT_FORMAT_BC1   3u
#define AGES_VT_FORMAT_BC3   4u
#define AGES_VT_FORMAT_BC4   5u
#define AGES_VT_FORMAT_BC5   6u
#define AGES_VT_LAYER_SRGB (1u << 0)

/* Priorities. */
#define AGES_VT_PRIORITY_LOWEST       0u
#define AGES_VT_PRIORITY_LOWER        1u
#define AGES_VT_PRIORITY_LOW          2u
#define AGES_VT_PRIORITY_BELOW_NORMAL 3u
#define AGES_VT_PRIORITY_NORMAL       4u
#define AGES_VT_PRIORITY_ABOVE_NORMAL 5u
#define AGES_VT_PRIORITY_HIGH         6u
#define AGES_VT_PRIORITY_HIGHEST      7u
#define AGES_VT_INVALIDATE_NORMAL 0u
#define AGES_VT_INVALIDATE_HIGH   1u   /* re-render before other pages */

/* ---- quality ------------------------------------------------------------- */

#define AGES_VT_QUALITY_VERSION 1u
#define AGES_VT_QUALITY_RESIDENCY_MIP_BIAS (1u << 0) /* bias mips down when a pool is over-subscribed */
#define AGES_VT_QUALITY_PREFETCH           (1u << 1) /* load up to two intermediate levels first */
#define AGES_VT_QUALITY_SORT_BY_PRIORITY   (1u << 2)

typedef struct ages_vt_quality {
    uint32_t size; uint32_t version;             /* AGES_VT_QUALITY_VERSION */
    /* UE code defaults in brackets. The *_editor values apply with
     * AGES_VT_FRAME_EDITOR_BUDGETS. */
    uint32_t max_uploads_per_frame;              /* load requests taken per update [2] */
    uint32_t max_uploads_per_frame_editor;       /* [32] */
    uint32_t max_pages_produced_per_frame;       /* [32] */
    uint32_t max_pages_produced_per_frame_editor;/* [500] */
    uint32_t max_continuous_updates;             /* [1] */
    uint32_t max_continuous_updates_editor;      /* [8] */
    uint32_t page_free_threshold;                /* frames unused before a slot may be reused [15] */
    uint32_t max_anisotropy;                     /* [8] */
    float residency_lower_bound;                 /* [0.95] */
    float residency_upper_bound;                 /* [0.95] */
    float residency_locked_upper_bound;          /* [0.65] */
    float residency_adjustment_rate;             /* [0.2] */
    float residency_max_mip_bias;                /* [4] */
    float mip_bias;                              /* user bias added to every texture [0] */
    uint32_t flags;                              /* AGES_VT_QUALITY_* */
    uint32_t _pad0;
} ages_vt_quality;
AGES_ASSERT_SIZE(ages_vt_quality, 72);

/* ---- volume, pools, textures --------------------------------------------- */

/* The box a virtual texture covers. origin is the corner at u = 0, v = 0 on the
 * bottom face (lowest along axis_up). The axes are unit length and mutually
 * orthogonal; either handedness is accepted. */
typedef struct ages_vt_volume {
    double origin[3];
    ages_vec3 axis_u;
    ages_vec3 axis_v;
    ages_vec3 axis_up;
    float size_u, size_v, size_up;               /* host units, > 0 */
} ages_vt_volume;
AGES_ASSERT_SIZE(ages_vt_volume, 72);

#define AGES_VT_POOL_DESC_VERSION 1u
typedef struct ages_vt_pool_desc {
    uint32_t size; uint32_t version;             /* AGES_VT_POOL_DESC_VERSION */
    uint32_t tile_size;                          /* texels without border; power of two */
    uint32_t tile_border;                        /* texels; even, <= AGES_VT_MAX_TILE_BORDER */
    uint32_t layer_count;                        /* 1..AGES_VT_MAX_LAYERS */
    uint32_t width_in_pages;                     /* atlas is width x width pages, 2..256 */
    uint32_t layer_format[3];                    /* AGES_VT_FORMAT_* */
    uint32_t layer_flags[3];                     /* AGES_VT_LAYER_* */
} ages_vt_pool_desc;
AGES_ASSERT_SIZE(ages_vt_pool_desc, 48);

#define AGES_VT_POOL_INFO_VERSION 1u
typedef struct ages_vt_pool_info {
    uint32_t size; uint32_t version;
    ages_vt_pool_desc desc;
    uint32_t atlas_texels;                       /* width_in_pages * (tile_size + 2 * border) */
    uint32_t pages_total;                        /* usable slots (width^2 - 1) */
    uint32_t pages_used;
    uint32_t pages_locked;
    uint32_t pages_visible;                      /* used within page_free_threshold frames */
    float    mip_bias;                           /* current residency bias, >= 0 */
    uint32_t texture_count;
    uint32_t last_oversubscribed_frame;
} ages_vt_pool_info;
AGES_ASSERT_SIZE(ages_vt_pool_info, 88);

#define AGES_VT_TEXTURE_CONTINUOUS_UPDATE (1u << 0) /* re-render resident pages in turn */
#define AGES_VT_TEXTURE_CLEAR             (1u << 1) /* clear a page before rendering it */

#define AGES_VT_TEXTURE_DESC_VERSION 1u
typedef struct ages_vt_texture_desc {
    uint32_t size; uint32_t version;             /* AGES_VT_TEXTURE_DESC_VERSION */
    ages_vt_pool pool;                           /* layer count must match the material type */
    uint32_t material_type;                      /* AGES_VT_MATERIAL_* */
    uint32_t width_in_pages;                     /* power of two, 1..4096 */
    uint32_t height_in_pages;                    /* power of two, 1..4096 */
    uint32_t remove_low_mips;                    /* 0..5 */
    uint32_t priority;                           /* AGES_VT_PRIORITY_* */
    uint32_t flags;                              /* AGES_VT_TEXTURE_* */
    ages_vt_volume volume;
} ages_vt_texture_desc;
AGES_ASSERT_SIZE(ages_vt_texture_desc, 112);

#define AGES_VT_TEXTURE_ROOT_MAPPED (1u << 0)    /* coarsest level resident: safe to sample */

#define AGES_VT_TEXTURE_INFO_VERSION 1u
typedef struct ages_vt_texture_info {
    uint32_t size; uint32_t version;
    ages_vt_texture_desc desc;
    uint32_t table_id;                           /* 0..15; written into feedback words */
    uint32_t max_level;                          /* coarsest level */
    uint32_t page_table_width;                   /* texels of mip 0 */
    uint32_t page_table_height;
    uint32_t page_table_mips;                    /* max_level + 1 */
    uint32_t flags;                              /* AGES_VT_TEXTURE_ROOT_MAPPED */
    uint32_t resident_pages;
    uint32_t locked_pages;
} ages_vt_texture_info;
AGES_ASSERT_SIZE(ages_vt_texture_info, 152);

/* Settings as an engine's authoring asset would hold them (UE's
 * RuntimeVirtualTexture asset). describe_rvt turns them and a volume into a pool
 * description and a texture description. */
#define AGES_VT_RVT_SETTINGS_VERSION 1u
typedef struct ages_vt_rvt_settings {
    uint32_t size; uint32_t version;             /* AGES_VT_RVT_SETTINGS_VERSION */
    uint32_t material_type;                      /* AGES_VT_MATERIAL_* */
    uint32_t size_in_pages;                      /* longer axis; power of two [256] */
    uint32_t tile_size;                          /* [256] */
    uint32_t tile_border;                        /* [4] */
    uint32_t compress;                           /* 0 = uncompressed formats [1] */
    uint32_t remove_low_mips;                    /* [0] */
    uint32_t pool_width_in_pages;                /* [32] */
    uint32_t _pad0;
} ages_vt_rvt_settings;
AGES_ASSERT_SIZE(ages_vt_rvt_settings, 40);

/* ---- frame ---------------------------------------------------------------- */

#define AGES_VT_FRAME_PRODUCER_NOT_READY (1u << 0) /* engine cannot render pages now: allocate none */
#define AGES_VT_FRAME_EDITOR_BUDGETS     (1u << 1)
#define AGES_VT_FRAME_UNTHROTTLED        (1u << 2) /* no upload or production budget (loading screens, tests) */

#define AGES_VT_FRAME_INPUT_VERSION 1u
typedef struct ages_vt_frame_input {
    uint32_t size; uint32_t version;             /* AGES_VT_FRAME_INPUT_VERSION */
    uint64_t frame;                              /* must not decrease */
    double   render_origin[3];                   /* constants are relative to this (usually the camera) */
    uint32_t flags;                              /* AGES_VT_FRAME_* */
    uint32_t _pad0;
} ages_vt_frame_input;
AGES_ASSERT_SIZE(ages_vt_frame_input, 48);

#define AGES_VT_PAGE_CLEAR      (1u << 0)
#define AGES_VT_PAGE_LOCKED     (1u << 1)
#define AGES_VT_PAGE_CONTINUOUS (1u << 2)        /* refresh of a page already mapped */

/* One page to render. The view is orthographic: its centre is `center` on the
 * volume's top face, it looks along -axis_up, spans +-half_u along axis_u and
 * +-half_v along axis_v (border included) and reaches `depth` down. The result
 * (tile_size + 2 * border)^2 goes to pool slot (dest_x, dest_y) in every layer;
 * texel (0, 0) is at uv_min. */
typedef struct ages_vt_page {
    uint64_t id;                                 /* for pages_discard; valid until the next update */
    ages_vt_texture texture;
    ages_vt_pool pool;
    double   center[3];
    ages_vec3 axis_u;
    ages_vec3 axis_v;
    ages_vec3 axis_up;
    float    half_u, half_v, depth;
    float    uv_min[2];                          /* in the texture's [0,1]^2, border included */
    float    uv_size[2];
    uint32_t dest_x, dest_y;                     /* slot, in pages */
    uint32_t level;
    uint32_t priority;                           /* AGES_VT_PRIORITY_* */
    uint32_t flags;                              /* AGES_VT_PAGE_* */
    uint32_t table_id;
} ages_vt_page;
AGES_ASSERT_SIZE(ages_vt_page, 136);

/* One page-table quad. vaddress and vlog_size are in mip-0 units whatever the
 * destination mip: draw into mip m with that mip's viewport, positions divided by
 * the mip-0 table size. Texel value written: vlevel | ptile_x << 4 | ptile_y << 12.
 * Records of one range must be applied in order (later ones overwrite). */
typedef struct ages_vt_table_write {
    uint32_t vaddress;                           /* Morton */
    uint16_t ptile;                              /* pool_x | pool_y << 8 */
    uint8_t  vlevel;                             /* level of the page shown */
    uint8_t  vlog_size;                          /* the quad is 2^vlog_size texels of mip 0 a side */
} ages_vt_table_write;
AGES_ASSERT_SIZE(ages_vt_table_write, 8);

typedef struct ages_vt_table_range {
    ages_vt_texture texture;
    uint32_t mip;
    uint32_t first;                              /* into writes[] */
    uint32_t count;
    uint32_t _pad0;
} ages_vt_table_range;
AGES_ASSERT_SIZE(ages_vt_table_range, 24);

/* Per-texture shader constants. float4/uint4 only, so the C layout is the HLSL
 * layout (scripts/gen_vt_hlsl.py emits the twin). */
typedef struct ages_vt_gpu_texture {
    float    origin_cr[4];                       /* volume origin - render_origin */
    float    axis_u_over_size[4];                /* u = dot(p_cr - origin_cr, this) */
    float    axis_v_over_size[4];
    float    axis_up_over_size[4];               /* normalised height */
    float    height_unpack[4];                   /* x = size_up, y = dot(origin, axis_up) */
    uint32_t table[4];                           /* width pages, height pages, max level, table_id << 28 */
    float    atlas[4];                           /* page+border / atlas, tile / atlas, border / atlas, log2 max aniso */
    float    bias[4];                            /* x = mip bias, y = log2 tile size, w = 1 when safe to sample */
} ages_vt_gpu_texture;
AGES_ASSERT_SIZE(ages_vt_gpu_texture, 128);

#define AGES_VT_OUT_MORE_PENDING (1u << 0)       /* an array was too small; the rest comes next update */
#define AGES_VT_OUT_FULL_REFRESH (1u << 1)       /* page tables were rewritten (after a state load or flush) */

#define AGES_VT_FRAME_OUTPUT_VERSION 1u
typedef struct ages_vt_frame_output {
    uint32_t size; uint32_t version;             /* AGES_VT_FRAME_OUTPUT_VERSION */
    /* Host-owned arrays, filled by update. */
    ages_vt_page* pages;
    ages_vt_table_write* writes;
    ages_vt_table_range* ranges;
    ages_vt_gpu_texture* constants;              /* indexed by table_id */
    uint32_t page_capacity;                      /* also caps production this frame */
    uint32_t write_capacity;
    uint32_t range_capacity;                     /* >= max_textures * max_levels always suffices */
    uint32_t constant_capacity;                  /* AGES_VT_MAX_TEXTURES */
    /* Results. */
    uint32_t page_count;
    uint32_t write_count;
    uint32_t range_count;
    uint32_t constant_count;                     /* highest live table_id + 1 */
    uint32_t flags;                              /* AGES_VT_OUT_* */
    /* Statistics for this update. */
    uint32_t requested_pages;                    /* unique pages in the feedback */
    uint32_t resident_pages;                     /* of those, already resident */
    uint32_t produced_pages;
    uint32_t throttled_pages;                    /* left for later by a budget */
    uint32_t failed_pages;                       /* no free slot */
    uint32_t invalid_words;                      /* feedback words that named nothing */
    uint32_t _pad0;
} ages_vt_frame_output;
AGES_ASSERT_SIZE(ages_vt_frame_output, 104);

#define AGES_VT_DEBUG_PAGE_LOCKED (1u << 0)
typedef struct ages_vt_debug_page {
    ages_vt_texture texture;
    uint32_t slot;                               /* x + y * pool width */
    uint32_t level;
    uint32_t vaddress;
    uint32_t age_frames;
    uint32_t flags;                              /* AGES_VT_DEBUG_PAGE_* */
    uint32_t _pad0;
} ages_vt_debug_page;
AGES_ASSERT_SIZE(ages_vt_debug_page, 32);

/* ---- function table ------------------------------------------------------- */

typedef struct ages_vt_api {
    uint32_t size; uint32_t version; /* sizeof(ages_vt_api), AGES_VT_API_MINOR */

    /* ANY */
    ages_result (AGES_CALL *default_quality)(ages_plugin_ctx* ctx, ages_vt_quality* out);
    /* Fills both descriptions; out_texture->pool is left null for the caller. */
    ages_result (AGES_CALL *describe_rvt)(ages_plugin_ctx* ctx, const ages_vt_rvt_settings* settings,
                                          const ages_vt_volume* volume, ages_vt_pool_desc* out_pool,
                                          ages_vt_texture_desc* out_texture);

    /* MAIN */
    ages_result (AGES_CALL *create)(ages_plugin_ctx* ctx, ages_vt* out);
    ages_result (AGES_CALL *destroy)(ages_plugin_ctx* ctx, ages_vt vt);
    ages_result (AGES_CALL *set_quality)(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_quality* quality);
    /* READ */
    ages_result (AGES_CALL *get_quality)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_quality* out);

    /* MAIN. pool_destroy returns AGES_ERR_STATE while a texture uses the pool. */
    ages_result (AGES_CALL *pool_create)(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_pool_desc* desc,
                                         ages_vt_pool* out);
    ages_result (AGES_CALL *pool_destroy)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool);
    /* READ */
    ages_result (AGES_CALL *pool_info)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool,
                                       ages_vt_pool_info* out);

    /* MAIN. A new texture requests its coarsest level and locks it in the pool.
     * Returns AGES_ERR_STATE when 16 textures are live. */
    ages_result (AGES_CALL *texture_create)(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_texture_desc* desc,
                                            ages_vt_texture* out);
    ages_result (AGES_CALL *texture_destroy)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture);
    /* Moves the box and invalidates every page. */
    ages_result (AGES_CALL *texture_set_volume)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                                const ages_vt_volume* volume);
    /* READ */
    ages_result (AGES_CALL *texture_info)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                          ages_vt_texture_info* out);

    /* MAIN. Words are untrusted GPU data; they are copied and deduplicated here.
     * frame_rendered is the frame whose GPU work wrote them. */
    ages_result (AGES_CALL *submit_feedback)(ages_plugin_ctx* ctx, ages_vt vt, const uint32_t* words,
                                             uint32_t count, uint64_t frame_rendered);
    /* MAIN. Ask for every page of `level` and coarser that touches the box
     * (preload). Boxes are host-space min and max corners (double[3]). */
    ages_result (AGES_CALL *request_region)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                            const double* aabb_min, const double* aabb_max, uint32_t level);
    /* MAIN. What is under the box changed: recently used pages are rendered again
     * (they stay visible meanwhile), the others are dropped. */
    ages_result (AGES_CALL *invalidate)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_texture texture,
                                        const double* aabb_min, const double* aabb_max, uint32_t priority);
    /* MAIN. Drop every page of every texture; locked pages are rendered again. */
    ages_result (AGES_CALL *flush)(ages_plugin_ctx* ctx, ages_vt vt);
    /* MAIN. Once per frame (DESIGN section 5.1). */
    ages_result (AGES_CALL *update)(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_frame_input* input,
                                    ages_vt_frame_output* output);
    /* MAIN. Pages of the last update the engine did not render; call before sampling. */
    ages_result (AGES_CALL *pages_discard)(ages_plugin_ctx* ctx, ages_vt vt, const uint64_t* page_ids,
                                           uint32_t count);
    /* READ. Occupied slots of a pool, by slot. AGES_ERR_BUFFER_TOO_SMALL sets
     * *out_count to the number needed. */
    ages_result (AGES_CALL *debug_pool_pages)(ages_plugin_ctx* ctx, ages_vt vt, ages_vt_pool pool,
                                              ages_vt_debug_page* out, uint32_t capacity, uint32_t* out_count);
} ages_vt_api;
AGES_ASSERT_SIZE(ages_vt_api, 8 + 20 * 8);

AGES_END_C

#endif /* AGES_VT_H */
