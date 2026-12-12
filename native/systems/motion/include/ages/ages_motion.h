/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_motion.h - ages_motion: inertialization, motion matching and warping.
 *
 * Lead-owned contract (docs/systems/animation/DESIGN.md section 5.3). Append-only
 * within API major 2. This header is our own code: handles, instance wiring
 * (skeletons, bones, curves, clips, databases), per-frame inputs and outputs,
 * and the function table. The library behind it ports Unreal Engine 5.9
 * inertialization and dead blending, the pose search index, schema channels and
 * search, the blend stack, root-motion warping and the pose warping nodes; those
 * files live in native/systems/motion/epic/ under the Unreal Engine EULA.
 *
 * Settings and cook inputs that mirror 5.9 field for field (inertialization and
 * dead-blend settings, schema channels, database search settings, the motion
 * matching node settings, orientation and stride warping settings) are in the
 * derived header native/systems/motion/epic/include/ages/epic/ages_motion_defs.h.
 * This header never includes it: those structs cross the ABI as pointers to
 * structs that start with their own size and version, null = the 5.9 defaults
 * (see settings_default).
 * Markings MAIN/READ/RANGE/ANY are defined in ages_anim.h.
 *
 * Four independent tools, usable separately:
 *   INERTIALIZER - post-process on any pose stream: on request, blend from the
 *                  last output pose to the new one without a crossfade
 *                  (inertialization or dead blending). Works on top of the
 *                  host engine's own animation system.
 *   MM CHARACTER - motion matching: searches cooked databases for the clip pose
 *                  that best matches the character's pose and desired trajectory,
 *                  plays it with an inertial blend stack, outputs pose and root motion.
 *   WARPER       - root-motion warping toward named targets inside clip windows.
 *   POSE WARPER  - procedural orientation and stride warping on a pose.
 */
#ifndef AGES_MOTION_H
#define AGES_MOTION_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_MOTION_SYSTEM_NAME  "motion"
#define AGES_MOTION_API_MAJOR    2u
#define AGES_MOTION_API_MINOR    0u
#define AGES_MOTION_STATE_SCHEMA 1u

#define AGES_MOTION_SCHEMA_BLOB_VERSION   1u
#define AGES_MOTION_DATABASE_BLOB_VERSION 1u

#define AGES_MOTION_CHUNK_INERTIALIZERS AGES_FOURCC('M','I','N','R') /* REQUIRED */
#define AGES_MOTION_CHUNK_MM_CHARACTERS AGES_FOURCC('M','M','M','C') /* REQUIRED: blend stack, history */
#define AGES_MOTION_CHUNK_WARPERS       AGES_FOURCC('M','W','R','P') /* REQUIRED */
#define AGES_MOTION_CHUNK_POSE_WARPERS  AGES_FOURCC('M','P','W','P') /* REQUIRED */

AGES_DEFINE_HANDLE(ages_inertializer);
AGES_DEFINE_HANDLE(ages_mm_character);
AGES_DEFINE_HANDLE(ages_warper);
AGES_DEFINE_HANDLE(ages_pose_warper);

/* ======================================================================== *
 *  Inertialization
 * ======================================================================== */
#define AGES_INERTIAL_SPACE_DEFAULT        0 /* local (parent) space */
#define AGES_INERTIAL_SPACE_WORLD          1 /* difference measured in world space */
#define AGES_INERTIAL_SPACE_WORLD_ROTATION 2 /* world-space rotation only */

typedef struct ages_inertializer_desc {
    uint32_t size; uint32_t version;     /* AGES_INERTIALIZER_DESC_VERSION */
    ages_asset_id skeleton;
    const void* settings;                /* ages_inertializer_settings (ages_motion_defs.h), copied; null = defaults */
    const float* bone_duration_scale;    /* [bone_count] blend profile (copied), null = 1 */
    const int32_t* filtered_bones;       /* bones never inertialized (copied) */
    uint32_t filtered_bone_count;
    uint32_t curve_count;
    const uint32_t* curve_name_ids;      /* [curve_count] curve layout (copied) */
    uint64_t user_data;
} ages_inertializer_desc;
#define AGES_INERTIALIZER_DESC_VERSION 2u
AGES_ASSERT_SIZE(ages_inertializer_desc, 64);

/* MAIN. Takes effect at the next inertialize_range for that instance; several
 * requests in one frame keep the shortest duration (as the 5.9 node does). */
typedef struct ages_inertialize_request {
    ages_inertializer inst;
    float    duration;                   /* s; < 0 = default_duration */
    int32_t  space;                      /* AGES_INERTIAL_SPACE_* */
    int32_t  ease;                       /* AGES_EASE_*, -1 = default */
    uint32_t tag;                        /* ages_name_id, for debugging; 0 */
    const float* bone_duration_scale;    /* per-request blend profile, null = the desc's */
} ages_inertialize_request;
AGES_ASSERT_SIZE(ages_inertialize_request, 32);

#define AGES_INERTIAL_FRAME_RESET 1u     /* drop all blends (teleport, respawn) */

/* Item i = instances[i]. poses[i] holds the new (target) LOCAL pose on input and
 * the inertialized pose on output; curves likewise in the desc's layout. The
 * library keeps the previous two output poses itself. */
typedef struct ages_inertialize_frame {
    uint32_t size; uint32_t version;     /* AGES_INERTIALIZE_FRAME_VERSION */
    float    dt;
    uint32_t flags;                      /* AGES_INERTIAL_FRAME_* */
    const ages_inertializer* instances;
    uint64_t instance_count;
    ages_transform* poses;
    const uint32_t* pose_offsets;
    float*   curves;                     /* or null */
    const uint32_t* curve_offsets;
    const ages_transform* world_from_model; /* [instance_count] for WORLD spaces; null = identity */
    uint32_t* blending;                  /* [instance_count] out: 1 while a blend runs; or null */
} ages_inertialize_frame;
#define AGES_INERTIALIZE_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_inertialize_frame, 80);

/* ======================================================================== *
 *  Motion matching: assets
 *  Schemas and databases are cooked from ages_mm_schema_desc and
 *  ages_mm_database_desc (ages_motion_defs.h) by schema_cook and database_cook.
 * ======================================================================== */
typedef struct ages_mm_database_info {
    uint32_t size; uint32_t version;     /* AGES_MM_DATABASE_INFO_VERSION */
    uint64_t schema_hash;
    uint32_t pose_count;
    uint32_t feature_dims;
    uint32_t entry_count;
    int32_t  search_mode;
    uint64_t index_bytes;
} ages_mm_database_info;
#define AGES_MM_DATABASE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_mm_database_info, 40);

/* ======================================================================== *
 *  Motion matching: characters
 * ======================================================================== */
typedef struct ages_mm_character_desc {
    uint32_t size; uint32_t version;     /* AGES_MM_CHARACTER_DESC_VERSION */
    ages_asset_id skeleton;
    const ages_asset_id* databases;      /* searched in order (copied) */
    uint32_t database_count;
    uint32_t curve_count;
    const uint32_t* curve_name_ids;      /* [curve_count] output curve layout (copied) */
    const void* settings;                /* ages_mm_character_settings (ages_motion_defs.h), copied; null = defaults */
    uint64_t user_data;
} ages_mm_character_desc;
#define AGES_MM_CHARACTER_DESC_VERSION 2u
AGES_ASSERT_SIZE(ages_mm_character_desc, 56);

#define AGES_MM_INPUT_FORCE_SEARCH 1u    /* search this frame even if throttled */
#define AGES_MM_INPUT_INTERRUPT    2u    /* drop the continuing pose bias */
#define AGES_MM_INPUT_NO_SEARCH    4u    /* keep playing, do not search */
#define AGES_MM_INPUT_RESET        8u    /* clear history and blend stack */

/* Per-character input for one frame (hot path, versioned by the API minor). */
typedef struct ages_mm_input {
    ages_transform world_from_model;     /* the character's transform */
    const ages_trajectory_sample* trajectory; /* world space, covering the schema's offsets */
    uint32_t trajectory_count;
    uint32_t flags;                      /* AGES_MM_INPUT_* */
    float    play_rate_multiplier;       /* 1 */
    uint32_t tag_filter;                 /* only entries with this tag, 0 = all */
} ages_mm_input;
AGES_ASSERT_SIZE(ages_mm_input, 72);

#define AGES_MM_RESULT_MIRRORED   1u
#define AGES_MM_RESULT_SEARCHED   2u     /* a search ran this frame */
#define AGES_MM_RESULT_SWITCHED   4u     /* the pose changed (a blend started) */

typedef struct ages_mm_result {
    ages_asset_id database;
    ages_asset_id clip;
    int32_t  pose_index;
    uint32_t flags;                      /* AGES_MM_RESULT_* */
    float    time;                       /* clip time playing */
    float    cost;                       /* cost of the selected pose (last search) */
    float    play_rate;
    uint32_t _pad0;
} ages_mm_result;
AGES_ASSERT_SIZE(ages_mm_result, 40);

typedef struct ages_mm_frame {
    uint32_t size; uint32_t version;     /* AGES_MM_FRAME_VERSION */
    float    dt;
    uint32_t flags;                      /* reserved, 0 */
    const ages_mm_character* instances;
    uint64_t instance_count;
    const ages_mm_input* inputs;         /* [instance_count] */
    ages_transform* poses;               /* out, LOCAL */
    const uint32_t* pose_offsets;
    ages_transform* root_motion;         /* [instance_count] out, or null */
    float*   curves;                     /* out, or null */
    const uint32_t* curve_offsets;
    ages_mm_result* results;             /* [instance_count] out, or null */
    ages_anim_event* events;             /* [instance_count * max_events] out, or null */
    uint32_t* event_counts;
    uint32_t max_events;
    uint32_t _pad0;
} ages_mm_frame;
#define AGES_MM_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_mm_frame, 112);

/* Debugger readback of the last search: best candidates and per-channel cost. */
#define AGES_MM_DEBUG_CHANNELS 8u
typedef struct ages_mm_candidate {
    ages_asset_id clip;
    int32_t  pose_index;
    uint32_t flags;                      /* AGES_MM_RESULT_MIRRORED */
    float    time;
    float    cost;
    float    channel_cost[AGES_MM_DEBUG_CHANNELS]; /* first 8 top-level channels */
} ages_mm_candidate;
AGES_ASSERT_SIZE(ages_mm_candidate, 56);

/* ======================================================================== *
 *  Root-motion warping
 * ======================================================================== */
typedef struct ages_warper_desc {
    uint32_t size; uint32_t version;     /* AGES_WARPER_DESC_VERSION */
    uint64_t user_data;
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
} ages_warper_desc;
#define AGES_WARPER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_warper_desc, 24);

#define AGES_WARP_TARGET_FOLLOW 1u       /* re-read the target every frame (else fixed at window start) */

typedef struct ages_warp_target {
    uint32_t name_id;                    /* matches AGES_CLIP_EVENT_WARP name_id */
    uint32_t flags;                      /* AGES_WARP_TARGET_* */
    ages_transform world;
} ages_warp_target;
AGES_ASSERT_SIZE(ages_warp_target, 56);

/* Per-instance input. The clip must be registered with this library (its warp
 * windows are read from its events). */
typedef struct ages_warp_input {
    ages_transform world_from_model;
    ages_transform root_motion;          /* this frame's unwarped delta (from ages_anim / host) */
    ages_asset_id clip;                  /* 0 = no clip: root motion passes through */
    float    prev_time;                  /* clip time last frame */
    float    time;                       /* clip time now */
    float    weight;                     /* clip blend weight */
    float    play_rate;
    const ages_warp_target* targets;
    uint32_t target_count;
    uint32_t flags;                      /* reserved, 0 */
} ages_warp_input;
AGES_ASSERT_SIZE(ages_warp_input, 136);

typedef struct ages_warp_frame {
    uint32_t size; uint32_t version;     /* AGES_WARP_FRAME_VERSION */
    float    dt;
    uint32_t flags;                      /* reserved, 0 */
    const ages_warper* instances;
    uint64_t instance_count;
    const ages_warp_input* inputs;
    ages_transform* root_motion_out;     /* [instance_count] warped delta */
} ages_warp_frame;
#define AGES_WARP_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_warp_frame, 48);

/* ======================================================================== *
 *  Pose warping (orientation + stride in API 1.0; slope, root offset,
 *  steering and foot placement are reserved feature bits for API 1.1+)
 * ======================================================================== */
#define AGES_POSE_WARP_ORIENTATION 1u
#define AGES_POSE_WARP_STRIDE      2u
#define AGES_POSE_WARP_SLOPE       4u   /* reserved */
#define AGES_POSE_WARP_OFFSET_ROOT 8u   /* reserved */
#define AGES_POSE_WARP_STEERING   16u   /* reserved */

typedef struct ages_stride_leg {
    int32_t ik_foot;                     /* IK foot bone (target of the warp) */
    int32_t foot;                        /* FK foot bone */
    int32_t thigh;                       /* FK thigh bone */
    uint32_t _pad0;
} ages_stride_leg;
AGES_ASSERT_SIZE(ages_stride_leg, 16);

typedef struct ages_pose_warper_desc {
    uint32_t size; uint32_t version;     /* AGES_POSE_WARPER_DESC_VERSION */
    ages_asset_id skeleton;
    uint32_t features;                   /* AGES_POSE_WARP_* */
    int32_t  root_bone;
    /* orientation */
    const int32_t* spine_bones;          /* rotation is distributed over these (copied) */
    uint32_t spine_count;
    uint32_t ik_foot_count;
    const int32_t* ik_foot_bones;        /* counter-rotated (copied) */
    /* stride */
    const ages_stride_leg* legs;         /* (copied) */
    uint32_t leg_count;
    int32_t  pelvis_bone;
    const void* orientation_settings;    /* ages_orientation_warp_settings (ages_motion_defs.h), copied; null = defaults */
    const void* stride_settings;         /* ages_stride_warp_settings (ages_motion_defs.h), copied; null = defaults */
    uint64_t user_data;
} ages_pose_warper_desc;
#define AGES_POSE_WARPER_DESC_VERSION 2u
AGES_ASSERT_SIZE(ages_pose_warper_desc, 88);

#define AGES_POSE_WARP_MODE_MANUAL 0     /* the host gives orientation angle / stride scale */
#define AGES_POSE_WARP_MODE_GRAPH  1     /* derived from root motion vs locomotion velocity */

typedef struct ages_pose_warp_input {
    ages_vec3 locomotion_velocity;       /* MODEL, host units/s */
    float    orientation_angle;          /* rad about up (MANUAL) */
    ages_vec3 root_motion_velocity;      /* MODEL, host units/s (GRAPH) */
    float    stride_scale;               /* MANUAL, 1 */
    ages_vec3 floor_normal;              /* MODEL; zero = up */
    float    weight;                     /* 0..1 */
    int32_t  mode;                       /* AGES_POSE_WARP_MODE_* */
    uint32_t flags;                      /* reserved, 0 */
} ages_pose_warp_input;
AGES_ASSERT_SIZE(ages_pose_warp_input, 56);

typedef struct ages_pose_warp_frame {
    uint32_t size; uint32_t version;     /* AGES_POSE_WARP_FRAME_VERSION */
    float    dt;
    uint32_t flags;                      /* reserved, 0 */
    const ages_pose_warper* instances;
    uint64_t instance_count;
    const ages_pose_warp_input* inputs;
    ages_transform* poses;               /* in/out LOCAL */
    const uint32_t* pose_offsets;
    ages_transform* root_motion;         /* in/out, or null */
} ages_pose_warp_frame;
#define AGES_POSE_WARP_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_pose_warp_frame, 64);

/* ======================================================================== *
 *  Trajectory prediction helper (ANY)
 *  Critically damped springs on velocity and facing; our own code. Hosts with
 *  their own movement prediction pass trajectories directly instead.
 * ======================================================================== */
typedef struct ages_trajectory_predict_desc {
    uint32_t size; uint32_t version;     /* AGES_TRAJECTORY_PREDICT_DESC_VERSION */
    ages_vec3 position;                  /* world */
    float    _pad0;
    ages_quat facing;
    ages_vec3 velocity;                  /* world, host units/s */
    float    velocity_half_life;         /* s, 0.2 */
    ages_vec3 desired_velocity;
    float    facing_half_life;           /* s, 0.1 */
    ages_quat desired_facing;
    uint32_t sample_count;               /* future samples to write */
    float    sample_dt;                  /* s between samples */
} ages_trajectory_predict_desc;
#define AGES_TRAJECTORY_PREDICT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_trajectory_predict_desc, 96);

/* ======================================================================== *
 *  Settings kinds (settings_default): the structs are in ages_motion_defs.h
 * ======================================================================== */
#define AGES_MOTION_SETTINGS_INERTIALIZER    1 /* ages_inertializer_settings */
#define AGES_MOTION_SETTINGS_MM_CHARACTER    2 /* ages_mm_character_settings */
#define AGES_MOTION_SETTINGS_ORIENTATION_WARP 3 /* ages_orientation_warp_settings */
#define AGES_MOTION_SETTINGS_STRIDE_WARP     4 /* ages_stride_warp_settings */
#define AGES_MOTION_SETTINGS_MM_SCHEMA       5 /* ages_mm_schema_desc: rate, preprocessor, mirror axis; no channels */
#define AGES_MOTION_SETTINGS_MM_DATABASE     6 /* ages_mm_database_desc: search settings; no schema or entries */

/* ======================================================================== *
 *  The function table
 * ======================================================================== */
typedef struct ages_motion_api {
    uint32_t size; uint32_t version;     /* version = AGES_MOTION_API_MINOR */

    /* -- assets: AGES_ASSET_SKELETON, _CLIP, _MM_SCHEMA, _MM_DATABASE -- */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags); /* MAIN */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);              /* MAIN */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out); /* READ */

    /* -- cooking (ANY; database_cook uses host parallel_for if available) -- */
    /* desc: ages_mm_schema_desc / ages_mm_database_desc (ages_motion_defs.h). */
    ages_result (AGES_CALL *schema_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                         const void* desc, const ages_writer* out);
    ages_result (AGES_CALL *database_cook)(ages_plugin_ctx* ctx, const void* desc,
                                           const ages_writer* out);
    ages_result (AGES_CALL *database_info)(ages_plugin_ctx* ctx, ages_asset_id database,
                                           ages_mm_database_info* out);              /* READ */
    /* ANY. Writes desc->sample_count future samples (time = k * sample_dt). */
    ages_result (AGES_CALL *trajectory_predict)(ages_plugin_ctx* ctx, const ages_trajectory_predict_desc* desc,
                                                ages_trajectory_sample* out);

    /* -- inertialization -- */
    ages_result (AGES_CALL *inertializer_create)(ages_plugin_ctx* ctx, const ages_inertializer_desc* desc,
                                                 ages_inertializer* out);            /* MAIN */
    ages_result (AGES_CALL *inertializer_destroy)(ages_plugin_ctx* ctx, ages_inertializer inst); /* MAIN */
    ages_result (AGES_CALL *inertialize_request)(ages_plugin_ctx* ctx, const ages_inertialize_request* reqs,
                                                 uint32_t count);                    /* MAIN */
    void (AGES_CALL *inertialize_range)(ages_plugin_ctx* ctx, const ages_inertialize_frame* frame,
                                        uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- motion matching -- */
    ages_result (AGES_CALL *mm_create)(ages_plugin_ctx* ctx, const ages_mm_character_desc* desc,
                                       ages_mm_character* out);                      /* MAIN */
    ages_result (AGES_CALL *mm_destroy)(ages_plugin_ctx* ctx, ages_mm_character inst); /* MAIN */
    ages_result (AGES_CALL *mm_set_databases)(ages_plugin_ctx* ctx, ages_mm_character inst,
                                              const ages_asset_id* databases, uint32_t count); /* MAIN */
    ages_result (AGES_CALL *mm_debug_candidates)(ages_plugin_ctx* ctx, ages_mm_character inst,
                                                 ages_mm_candidate* out, uint32_t capacity,
                                                 uint32_t* out_count);               /* READ */
    void (AGES_CALL *mm_update_range)(ages_plugin_ctx* ctx, const ages_mm_frame* frame,
                                      uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- root-motion warping -- */
    ages_result (AGES_CALL *warper_create)(ages_plugin_ctx* ctx, const ages_warper_desc* desc,
                                           ages_warper* out);                        /* MAIN */
    ages_result (AGES_CALL *warper_destroy)(ages_plugin_ctx* ctx, ages_warper inst); /* MAIN */
    void (AGES_CALL *warp_range)(ages_plugin_ctx* ctx, const ages_warp_frame* frame,
                                 uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- pose warping -- */
    ages_result (AGES_CALL *pose_warper_create)(ages_plugin_ctx* ctx, const ages_pose_warper_desc* desc,
                                                ages_pose_warper* out);              /* MAIN */
    ages_result (AGES_CALL *pose_warper_destroy)(ages_plugin_ctx* ctx, ages_pose_warper inst); /* MAIN */
    void (AGES_CALL *pose_warp_range)(ages_plugin_ctx* ctx, const ages_pose_warp_frame* frame,
                                      uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- settings (ANY, no context state) -- */
    /* Fills a struct of ages_motion_defs.h (AGES_MOTION_SETTINGS_* kind) with the
     * 5.9 defaults in the host's units and radians. `out` must start with its own
     * size field set by the caller; a shorter (older) struct gets its prefix. */
    ages_result (AGES_CALL *settings_default)(ages_plugin_ctx* ctx, int32_t kind, void* out);
} ages_motion_api;
AGES_ASSERT_SIZE(ages_motion_api, 8 + 8 * 23);

AGES_END_C

#endif /* AGES_MOTION_H */
