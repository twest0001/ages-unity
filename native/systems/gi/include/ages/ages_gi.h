/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_gi.h - dynamic global illumination: public C API of the "gi" system
 * library (docs/systems/gi/DESIGN.md).
 *
 * The library is the CPU half only. It owns no GPU resource. It decides:
 *   - which "cards" (axis-aligned capture rectangles) represent each mesh,
 *   - where every visible card lives in the surface-cache atlas and at what
 *     resolution,
 *   - which cards to capture, and which to re-light, this frame,
 *   - which world-space radiance probes exist and which to trace this frame.
 * The host captures, lights, traces and gathers on the GPU, reading the records
 * below (HLSL twin: Packages/com.twest.ages.gi/Shaders/Contract/ages_gi_records.hlsl;
 * change both together).
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions are in the host's space and units. Card directions are mesh-local
 *     axes and probe clipmaps are cubes, so no up direction is needed.
 *   - "Camera-relative" = world position minus this frame's camera position.
 *   - No matrices.
 *
 * Threading: MAIN never concurrent with any other call into this system.
 * ANY (cards_build, default_settings) may run on any thread, concurrently.
 */
#ifndef AGES_GI_H
#define AGES_GI_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_GI_API_MAJOR 1u
#define AGES_GI_API_MINOR 0u
#define AGES_GI_STATE_SCHEMA 1u

#define AGES_GI_PAGE_SIZE 128u            /* atlas page edge, texels */
#define AGES_GI_MIN_CARD_RES 8u           /* smallest card edge, texels (power of two) */
#define AGES_GI_MAX_CARD_RES 512u         /* largest card edge, texels (power of two) */
#define AGES_GI_MAX_ATLAS_SIZE 8192u      /* atlas edge, texels */
#define AGES_GI_MAX_CARDS_PER_MESH 32u
#define AGES_GI_MAX_CARDS 65536u          /* instanced cards in one scene */
#define AGES_GI_MAX_CLIPMAPS 6u
#define AGES_GI_MAX_GRID_RES 64u          /* probe cells per clipmap edge */
#define AGES_GI_MAX_PROBES 65536u
#define AGES_GI_INVALID_INDEX 0xFFFFFFFFu

/* Card directions: the outward normal of the card, in mesh-local axes. */
#define AGES_GI_DIR_NEG_X 0u
#define AGES_GI_DIR_POS_X 1u
#define AGES_GI_DIR_NEG_Y 2u
#define AGES_GI_DIR_POS_Y 3u
#define AGES_GI_DIR_NEG_Z 4u
#define AGES_GI_DIR_POS_Z 5u
#define AGES_GI_DIR_COUNT 6u

AGES_DEFINE_HANDLE(ages_gi_scene);
AGES_DEFINE_HANDLE(ages_gi_mesh);
AGES_DEFINE_HANDLE(ages_gi_instance);
AGES_DEFINE_HANDLE(ages_gi_view);

/* ---- mesh cards --------------------------------------------------------------- */

/* One capture box in mesh space. The capture looks along -direction and covers
 * the box; `extent` is the half size on mesh-local x, y, z. */
typedef struct ages_gi_card {
    ages_vec3 center;
    uint32_t direction;     /* AGES_GI_DIR_* */
    ages_vec3 extent;
    float coverage;         /* triangle area facing `direction` inside the box / box face area, 0..1 */
} ages_gi_card;
AGES_ASSERT_SIZE(ages_gi_card, 32);

typedef struct ages_gi_card_build_desc {
    uint32_t size; uint32_t version;  /* AGES_GI_CARD_BUILD_VERSION */
    uint32_t max_cards;     /* 1..AGES_GI_MAX_CARDS_PER_MESH; 0 = 12 */
    uint32_t two_sided;     /* nonzero: triangles count for both facing directions */
    float min_area;         /* ignore clusters with less facing area than this, units^2 */
    float split_gap;        /* unused (layout only): depth splits come from the surfel clusters */
} ages_gi_card_build_desc;
#define AGES_GI_CARD_BUILD_VERSION 1u
AGES_ASSERT_SIZE(ages_gi_card_build_desc, 24);

/* ---- scene -------------------------------------------------------------------- */

#define AGES_GI_INSTANCE_TWO_SIDED 1u

typedef struct ages_gi_instance_desc {
    ages_gi_mesh mesh;
    ages_transform transform;   /* mesh to world; non-uniform scale allowed */
    uint32_t flags;             /* AGES_GI_INSTANCE_* */
    uint32_t _pad0;
} ages_gi_instance_desc;
AGES_ASSERT_SIZE(ages_gi_instance_desc, 64);

typedef struct ages_gi_instance_update {
    ages_gi_instance instance;
    ages_transform transform;
} ages_gi_instance_update;
AGES_ASSERT_SIZE(ages_gi_instance_update, 56);

/* ---- settings ------------------------------------------------------------------ */

/* Fill with default_settings, then change fields. Values are clamped. */
typedef struct ages_gi_settings {
    uint32_t size; uint32_t version;        /* AGES_GI_SETTINGS_VERSION */
    /* surface cache */
    uint32_t atlas_width;                   /* multiple of AGES_GI_PAGE_SIZE */
    uint32_t atlas_height;
    uint32_t max_cards;                     /* card table size (nearest cards win) */
    uint32_t card_min_res;                  /* cards that would be smaller are dropped */
    uint32_t card_max_res;
    uint32_t captures_per_frame;            /* cards */
    uint32_t capture_texels_per_frame;
    uint32_t direct_texels_per_frame;       /* surface-cache direct lighting budget */
    uint32_t indirect_texels_per_frame;     /* multi-bounce budget */
    /* radiance cache */
    uint32_t clipmap_count;                 /* 1..AGES_GI_MAX_CLIPMAPS */
    uint32_t grid_resolution;               /* cells per edge, 4..AGES_GI_MAX_GRID_RES, even */
    uint32_t max_probes;
    uint32_t probe_traces_per_frame;
    uint32_t probe_resolution;              /* octahedral texels per edge */
    uint32_t probe_keep_frames;             /* unused probes are freed after this many frames */
    /* distances, host units */
    float card_max_distance;
    float card_density;                     /* texels per host unit for a card 1 m from the camera */
    float probe_cell_size;                  /* clipmap 0 cell edge; each next clipmap doubles it */
} ages_gi_settings;
#define AGES_GI_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_gi_settings, 80);

/* ---- frame --------------------------------------------------------------------- */

#define AGES_GI_FRAME_CAMERA_CUT 1u        /* raise capture and probe budgets 4x this frame */
#define AGES_GI_FRAME_RECAPTURE_ALL 2u     /* materials changed: capture everything again */
#define AGES_GI_FRAME_LIGHTING_CHANGED 4u  /* lights jumped: re-light and re-trace as new */

typedef struct ages_gi_frame_input {
    uint32_t size; uint32_t version;  /* AGES_GI_FRAME_VERSION */
    double camera_position[3];
    uint32_t frame_index;
    uint32_t flags;                   /* AGES_GI_FRAME_* */
} ages_gi_frame_input;
#define AGES_GI_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_gi_frame_input, 40);

#define AGES_GI_RESET_ATLAS 1u    /* clear the atlas: every allocation is new */
#define AGES_GI_RESET_PROBES 2u   /* clear the probe radiance atlas */

typedef struct ages_gi_frame_counts {
    uint32_t size; uint32_t version;  /* AGES_GI_FRAME_VERSION */
    uint32_t card_count;              /* entries in the card table (holes have flags 0) */
    uint32_t capture_count;
    uint32_t direct_count;
    uint32_t indirect_count;
    uint32_t clipmap_count;
    uint32_t indirection_count;       /* clipmap_count * grid_resolution^3 */
    uint32_t probe_count;             /* entries in the probe table (holes have flags 0) */
    uint32_t probe_trace_count;
    uint32_t reset_flags;             /* AGES_GI_RESET_* */
    uint32_t atlas_texels_used;
} ages_gi_frame_counts;
AGES_ASSERT_SIZE(ages_gi_frame_counts, 48);

/* ---- GPU records (HLSL twin must match byte for byte) -------------------------- */

#define AGES_GI_CARD_VALID 1u      /* has an atlas rectangle */
#define AGES_GI_CARD_CAPTURED 2u   /* its texels hold a capture (set from the frame after the request) */
#define AGES_GI_CARD_TWO_SIDED 4u

typedef struct ages_gi_gpu_card {
    ages_vec3 center;       /* camera-relative */
    uint32_t atlas_xy;      /* x | y << 16, texels */
    ages_vec3 axis_x;       /* half-extent vectors of the oriented box */
    uint32_t atlas_size;    /* width | height << 16, texels */
    ages_vec3 axis_y;
    uint32_t flags;         /* AGES_GI_CARD_* */
    ages_vec3 axis_z;       /* half depth, pointing out of the card (the capture looks along -axis_z) */
    uint32_t instance_slot; /* low 32 bits of the instance id minus 1 */
} ages_gi_gpu_card;
AGES_ASSERT_SIZE(ages_gi_gpu_card, 64);

/* Draw instance `instance` orthographically into card_index's atlas rectangle.
 * u runs along axis_x, v along axis_y, depth 0 at +axis_z to 1 at -axis_z.
 * cross(axis_x, axis_y) points along axis_z unless the instance is mirrored
 * (negative scale determinant), so flip face culling for mirrored instances. */
#define AGES_GI_CAPTURE_NEW 1u /* new rectangle: clear its lighting history too;
                                * without it this is a refresh, keep the history.
                                * view_update also asks for refreshes unprompted,
                                * the longest-uncaptured cards first (1/8 of the
                                * capture budgets) */
typedef struct ages_gi_capture_request {
    ages_gi_instance instance;
    uint32_t card_index;
    uint32_t flags;         /* AGES_GI_CAPTURE_* */
} ages_gi_capture_request;
AGES_ASSERT_SIZE(ages_gi_capture_request, 16);

typedef struct ages_gi_gpu_clipmap {
    ages_vec3 origin;       /* camera-relative minimum corner of the grid */
    float cell_size;
    uint32_t base[3];       /* ring offset: table cell = (base + local cell) mod resolution */
    uint32_t resolution;
} ages_gi_gpu_clipmap;
AGES_ASSERT_SIZE(ages_gi_gpu_clipmap, 32);

/* The indirection buffer holds clipmap_count blocks of resolution^3 uint32
 * (x fastest, then y, then z, addressed by table cell): a probe index or
 * AGES_GI_INVALID_INDEX. A probe sits at the centre of its cell. */

#define AGES_GI_PROBE_VALID 1u
#define AGES_GI_PROBE_TRACED 2u   /* has radiance (set from the frame after the first trace) */
#define AGES_GI_PROBE_LEVEL_SHIFT 8u

typedef struct ages_gi_gpu_probe {
    ages_vec3 position;     /* camera-relative */
    uint32_t flags;         /* AGES_GI_PROBE_* | level << AGES_GI_PROBE_LEVEL_SHIFT */
} ages_gi_gpu_probe;
AGES_ASSERT_SIZE(ages_gi_gpu_probe, 16);

/* Host buffers for view_write. Each view must hold at least the count of the
 * matching ages_gi_frame_counts field, with the stride of its element. */
typedef struct ages_gi_frame_buffers {
    uint32_t size; uint32_t version;  /* AGES_GI_FRAME_VERSION */
    ages_view cards;          /* ages_gi_gpu_card[card_count] */
    ages_view captures;       /* ages_gi_capture_request[capture_count] */
    ages_view direct;         /* uint32 card index[direct_count] */
    ages_view indirect;       /* uint32 card index[indirect_count] */
    ages_view clipmaps;       /* ages_gi_gpu_clipmap[clipmap_count] */
    ages_view indirection;    /* uint32[indirection_count] */
    ages_view probes;         /* ages_gi_gpu_probe[probe_count] */
    ages_view probe_traces;   /* uint32 probe index[probe_trace_count] */
} ages_gi_frame_buffers;
AGES_ASSERT_SIZE(ages_gi_frame_buffers, 200);

typedef struct ages_gi_view_stats {
    uint32_t size; uint32_t version;  /* AGES_GI_FRAME_VERSION */
    uint32_t cards_wanted;
    uint32_t cards_allocated;
    uint32_t cards_captured;
    uint32_t cards_dropped;           /* wanted but no atlas space or table slot */
    uint32_t probes_alive;
    uint32_t probes_dropped;          /* requested but the pool was full */
} ages_gi_view_stats;
AGES_ASSERT_SIZE(ages_gi_view_stats, 32);

/* ---- function table ------------------------------------------------------------ */

typedef struct ages_gi_api {
    uint32_t size; uint32_t version; /* sizeof(ages_gi_api), AGES_GI_API_MINOR */

    /* ANY: the caller sets out->size and out->version. */
    ages_result (AGES_CALL *default_settings)(ages_plugin_ctx* ctx, ages_gi_settings* out);
    /* ANY: positions are ages_vec3, indices are uint32 (3 per triangle).
     * Writes at most max_cards records into out_cards (ages_gi_card). */
    ages_result (AGES_CALL *cards_build)(ages_plugin_ctx* ctx, const ages_gi_card_build_desc* desc, const ages_cview* positions, const ages_cview* indices, const ages_view* out_cards, uint32_t* out_count);

    /* MAIN */
    ages_result (AGES_CALL *scene_create)(ages_plugin_ctx* ctx, ages_gi_scene* out);
    /* Destroys the scene's instances and views too. */
    ages_result (AGES_CALL *scene_destroy)(ages_plugin_ctx* ctx, ages_gi_scene scene);
    /* MAIN: `cards` are ages_gi_card, copied. Meshes are shared by all scenes. */
    ages_result (AGES_CALL *mesh_register)(ages_plugin_ctx* ctx, const ages_cview* cards, ages_gi_mesh* out);
    /* MAIN: AGES_ERR_STATE while an instance still uses it. */
    ages_result (AGES_CALL *mesh_release)(ages_plugin_ctx* ctx, ages_gi_mesh mesh);
    /* MAIN: all or nothing. */
    ages_result (AGES_CALL *instances_create)(ages_plugin_ctx* ctx, ages_gi_scene scene, const ages_gi_instance_desc* descs, uint32_t count, ages_gi_instance* out);
    ages_result (AGES_CALL *instances_destroy)(ages_plugin_ctx* ctx, const ages_gi_instance* instances, uint32_t count);
    ages_result (AGES_CALL *instances_update)(ages_plugin_ctx* ctx, const ages_gi_instance_update* updates, uint32_t count);

    /* MAIN: one view = one camera's surface cache and radiance cache. */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_gi_scene scene, const ages_gi_settings* settings, ages_gi_view* out);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_gi_view view);
    /* MAIN: drops atlas and probes (the next frame reports AGES_GI_RESET_*). */
    ages_result (AGES_CALL *view_set_settings)(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_settings* settings);
    /* MAIN: plan one frame. `probe_points` (optional, may be null): world-space
     * ages_vec3 positions that need radiance probes, typically a sparse
     * read-back of visible surface positions. Without it, probes are placed
     * around the bounds of cards near the camera. */
    ages_result (AGES_CALL *view_update)(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_input* input, const ages_cview* probe_points, ages_gi_frame_counts* out_counts);
    /* MAIN: copy the planned frame. AGES_ERR_STATE without a view_update. */
    ages_result (AGES_CALL *view_write)(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_buffers* buffers);
    ages_result (AGES_CALL *view_stats)(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_view_stats* out);
    /* MAIN: the settings after clamping. Size host textures from these. */
    ages_result (AGES_CALL *view_get_settings)(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_settings* out);
} ages_gi_api;

AGES_END_C

#endif /* AGES_GI_H */
