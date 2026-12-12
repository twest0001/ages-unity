/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_retarget.h - ages_retarget: retargeting between any two skeletons, plus
 * full-body and limb IK on any skeleton.
 *
 * Lead-owned contract (docs/systems/animation/DESIGN.md section 5.2). Append-only
 * within API major 1. This header is our own code: rigs (goals, chains, the
 * solver stack), retargeters (poses, chain map, the op stack), instances,
 * per-frame inputs and outputs, tools and the function table. The library
 * behind it ports the 5.9 retargeting processor, its op stack, the rig IK
 * processor and its solvers, and the position-based full-body solver from
 * Unreal Engine source; those files live in native/systems/retarget/epic/ under
 * the Unreal Engine EULA.
 *
 * The solver and op settings structs mirror the 5.9 settings field for field and
 * are in the derived header
 * native/systems/retarget/epic/include/ages/epic/ages_retarget_defs.h. This
 * header never includes it: they cross the ABI as the `settings` pointer of
 * ages_rig_solver_desc and ages_retarget_op_desc (structs that start with their
 * own size and version), null = the 5.9 defaults (see settings_default).
 * Markings MAIN/READ/RANGE/ANY are defined in ages_anim.h.
 *
 * Model: a RIG describes one skeleton for IK and retargeting: named bone CHAINS
 * (start..end bone), named IK GOALS on bones, and an ordered IK SOLVER stack.
 * A RETARGETER pairs a source rig with a target rig: chain mapping, named
 * retarget poses (bind-pose corrections) for each side, and an ordered OP stack
 * that turns a source pose into a target pose each frame.
 */
#ifndef AGES_RETARGET_H
#define AGES_RETARGET_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_RETARGET_SYSTEM_NAME  "retarget"
#define AGES_RETARGET_API_MAJOR    1u
#define AGES_RETARGET_API_MINOR    1u
#define AGES_RETARGET_STATE_SCHEMA 1u

#define AGES_RETARGET_RIG_BLOB_VERSION        1u
#define AGES_RETARGET_RETARGETER_BLOB_VERSION 1u

#define AGES_RETARGET_CHUNK_IK_INSTANCES AGES_FOURCC('R','I','K','I') /* REQUIRED */
#define AGES_RETARGET_CHUNK_RT_INSTANCES AGES_FOURCC('R','R','T','I') /* REQUIRED: op state (springs, filters, plant points) */

#define AGES_RETARGET_MAX_GOALS   64u
#define AGES_RETARGET_MAX_CHAINS 128u
#define AGES_RETARGET_MAX_SOLVERS 32u
#define AGES_RETARGET_MAX_OPS     64u

AGES_DEFINE_HANDLE(ages_ik_instance);
AGES_DEFINE_HANDLE(ages_retarget_instance);

/* ======================================================================== *
 *  Rig cook input
 * ======================================================================== */
typedef struct ages_rig_goal_desc {
    const char* name;                    /* unique within the rig */
    int32_t  bone;                       /* the bone the goal drives */
    uint32_t flags;                      /* reserved, 0 */
} ages_rig_goal_desc;
AGES_ASSERT_SIZE(ages_rig_goal_desc, 16);

typedef struct ages_rig_chain_desc {
    const char* name;                    /* unique within the rig, e.g. "LeftLeg" */
    int32_t  start_bone;
    int32_t  end_bone;                   /* a descendant of start_bone (or equal) */
    const char* goal;                    /* IK goal name on this chain, or null */
} ages_rig_chain_desc;
AGES_ASSERT_SIZE(ages_rig_chain_desc, 24);

#define AGES_IK_SOLVER_FULL_BODY     1   /* ages_fbik_settings */
#define AGES_IK_SOLVER_LIMB          2   /* ages_limb_solver_settings */
#define AGES_IK_SOLVER_POLE          3   /* ages_pole_solver_settings */
#define AGES_IK_SOLVER_BODY_MOVER    4   /* ages_body_mover_settings */
#define AGES_IK_SOLVER_SET_TRANSFORM 5   /* ages_set_transform_settings */
#define AGES_IK_SOLVER_STRETCH_LIMB  6   /* ages_stretch_limb_settings */

typedef struct ages_rig_solver_desc {
    int32_t  kind;                       /* AGES_IK_SOLVER_* */
    uint32_t enabled;
    const void* settings;                /* the kind's settings struct (ages_retarget_defs.h), or null = defaults */
} ages_rig_solver_desc;
AGES_ASSERT_SIZE(ages_rig_solver_desc, 16);

typedef struct ages_rig_desc {
    uint32_t size; uint32_t version;     /* AGES_RIG_DESC_VERSION */
    const ages_rig_goal_desc* goals;
    uint32_t goal_count; uint32_t chain_count;
    const ages_rig_chain_desc* chains;
    const ages_rig_solver_desc* solvers; /* run in order */
    uint32_t solver_count;
    int32_t  retarget_root;              /* pelvis bone for retargeting, AGES_ANIM_NO_BONE if none */
    const int32_t* excluded_bones;       /* bones the solvers must not move */
    uint32_t excluded_count;
    uint32_t flags;                      /* reserved, 0 */
} ages_rig_desc;
#define AGES_RIG_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_rig_desc, 64);

/* ======================================================================== *
 *  Retargeter cook input
 * ======================================================================== */
/* A retarget pose: per-bone LOCAL rotation deltas applied on top of the rig's
 * reference pose, plus a root (retarget_root bone) translation offset. Used to
 * line the two skeletons up (e.g. A-pose vs T-pose) before retargeting. */
typedef struct ages_retarget_pose_desc {
    const char* name;
    const ages_quat* bone_rotation_offsets; /* [bone_count]; identity = unchanged */
    ages_vec3 root_translation_offset;    /* MODEL space, host units */
    uint32_t bone_count;
} ages_retarget_pose_desc;
AGES_ASSERT_SIZE(ages_retarget_pose_desc, 32);

typedef struct ages_retarget_chain_map {
    const char* target_chain;
    const char* source_chain;            /* null = not retargeted */
} ages_retarget_chain_map;
AGES_ASSERT_SIZE(ages_retarget_chain_map, 16);

#define AGES_RETARGET_OP_SCALE_SOURCE      1  /* ages_rt_scale_source_settings */
#define AGES_RETARGET_OP_PELVIS_MOTION     2  /* ages_rt_pelvis_motion_settings */
#define AGES_RETARGET_OP_FK_CHAINS         3  /* ages_rt_fk_chains_settings */
#define AGES_RETARGET_OP_IK_CHAINS         4  /* ages_rt_ik_chains_settings */
#define AGES_RETARGET_OP_RUN_IK            5  /* ages_rt_run_ik_settings: run the target rig's IK solvers */
#define AGES_RETARGET_OP_ROOT_MOTION       6  /* ages_rt_root_motion_settings */
#define AGES_RETARGET_OP_PIN_BONE          7  /* ages_rt_pin_bone_settings */
#define AGES_RETARGET_OP_SPEED_PLANTING    8  /* ages_rt_speed_planting_settings */
#define AGES_RETARGET_OP_STRIDE_WARPING    9  /* ages_rt_stride_warping_settings */
#define AGES_RETARGET_OP_FLOOR_CONSTRAINT 10  /* ages_rt_floor_constraint_settings */
#define AGES_RETARGET_OP_BLEND_TO_SOURCE  11  /* ages_rt_blend_to_source_settings */
#define AGES_RETARGET_OP_OFFSET_GOALS     12  /* ages_rt_offset_goals_settings */
#define AGES_RETARGET_OP_SCALE_GOALS      13  /* ages_rt_scale_goals_settings */
#define AGES_RETARGET_OP_STRETCH_CHAIN    14  /* ages_rt_stretch_chain_settings */
#define AGES_RETARGET_OP_ALIGN_POLE       15  /* ages_rt_align_pole_settings */
#define AGES_RETARGET_OP_ADDITIVE_POSE    16  /* ages_rt_additive_pose_settings */
#define AGES_RETARGET_OP_COPY_BASE_POSE   17  /* ages_rt_copy_base_pose_settings */
#define AGES_RETARGET_OP_CURVE_REMAP      18  /* ages_rt_curve_remap_settings */
#define AGES_RETARGET_OP_FILTER_BONE      19  /* ages_rt_filter_bone_settings */
#define AGES_RETARGET_OP_RETARGET_POSE    20  /* ages_rt_retarget_pose_settings */

/* Sides, for pose_auto_align and op settings. */
#define AGES_RT_SOURCE 0
#define AGES_RT_TARGET 1

typedef struct ages_retarget_op_desc {
    int32_t  kind;                       /* AGES_RETARGET_OP_* */
    uint32_t enabled;
    int32_t  parent;                     /* index of the parent op (child ops run inside it), -1 */
    uint32_t lod_threshold;              /* 0 = every LOD; else skipped when the instance lod >= this */
    const char* name;                    /* unique within the stack */
    const void* settings;                /* the kind's settings struct (ages_retarget_defs.h), or null = defaults */
} ages_retarget_op_desc;
AGES_ASSERT_SIZE(ages_retarget_op_desc, 32);

typedef struct ages_retargeter_desc {
    uint32_t size; uint32_t version;     /* AGES_RETARGETER_DESC_VERSION */
    ages_asset_id source_rig;            /* registered AGES_ASSET_RIG ids; the blob */
    ages_asset_id target_rig;            /* references them by content hash */
    const ages_retarget_pose_desc* source_poses;
    uint32_t source_pose_count; uint32_t target_pose_count;
    const ages_retarget_pose_desc* target_poses;
    uint32_t source_pose_current;        /* index of the pose in use */
    uint32_t target_pose_current;
    const ages_retarget_chain_map* chain_map;
    uint32_t chain_map_count; uint32_t op_count;
    const ages_retarget_op_desc* ops;    /* run in order (children inside parents) */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
} ages_retargeter_desc;
#define AGES_RETARGETER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_retargeter_desc, 88);

/* ======================================================================== *
 *  Runtime: IK instances (a rig's solver stack on any pose)
 * ======================================================================== */
typedef struct ages_ik_instance_desc {
    uint32_t size; uint32_t version;     /* AGES_IK_INSTANCE_DESC_VERSION */
    ages_asset_id rig;
    uint64_t user_data;
} ages_ik_instance_desc;
#define AGES_IK_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_ik_instance_desc, 24);

#define AGES_IK_SPACE_ADDITIVE 0  /* relative to the goal bone's input transform */
#define AGES_IK_SPACE_MODEL    1  /* MODEL space */
#define AGES_IK_SPACE_WORLD    2  /* world; needs ages_ik_frame.world_from_model */

typedef struct ages_ik_goal {
    uint32_t goal;                       /* index into the rig's goals */
    uint32_t enabled;
    int32_t  position_space;             /* AGES_IK_SPACE_* */
    int32_t  rotation_space;             /* AGES_IK_SPACE_* */
    float    position_alpha;             /* 0..1 */
    float    rotation_alpha;             /* 0..1 */
    ages_vec3 position;
    float    _pad0;
    ages_quat rotation;
} ages_ik_goal;
AGES_ASSERT_SIZE(ages_ik_goal, 56);

#define AGES_IK_FRAME_POSE_LOCAL 1u /* poses are LOCAL in and out (default MODEL) */

/* Item i = instances[i]. poses is read (input pose) and overwritten (solved). */
typedef struct ages_ik_frame {
    uint32_t size; uint32_t version;     /* AGES_IK_FRAME_VERSION */
    uint32_t flags; uint32_t _pad0;      /* AGES_IK_FRAME_* */
    const ages_ik_instance* instances;
    uint64_t instance_count;
    ages_transform* poses;
    const uint32_t* pose_offsets;        /* [instance_count] */
    const ages_ik_goal* goals;           /* concatenated per instance */
    const uint32_t* goal_offsets;        /* [instance_count] */
    const uint32_t* goal_counts;         /* [instance_count] */
    const ages_transform* world_from_model; /* [instance_count] or null (identity) */
} ages_ik_frame;
#define AGES_IK_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_ik_frame, 80);

/* ======================================================================== *
 *  Runtime: retarget instances
 * ======================================================================== */
typedef struct ages_retarget_instance_desc {
    uint32_t size; uint32_t version;     /* AGES_RETARGET_INSTANCE_DESC_VERSION */
    ages_asset_id retargeter;
    uint32_t lod;                        /* ops above their LOD threshold are skipped */
    uint32_t flags;                      /* reserved, 0 */
    uint64_t user_data;
} ages_retarget_instance_desc;
#define AGES_RETARGET_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_retarget_instance_desc, 32);

#define AGES_RETARGET_FRAME_RESET     1u /* reset op history (teleport, new clip) */
#define AGES_RETARGET_FRAME_OUT_LOCAL 2u /* write LOCAL target poses (default MODEL) */

/* Item i = instances[i]. Source poses are MODEL space without scale (the
 * scale-source op scales them). Curves cross as (name_id, value) lists. */
typedef struct ages_retarget_frame {
    uint32_t size; uint32_t version;     /* AGES_RETARGET_FRAME_VERSION */
    float    dt;
    uint32_t flags;                      /* AGES_RETARGET_FRAME_* */
    const ages_retarget_instance* instances;
    uint64_t instance_count;
    const ages_transform* source_poses;
    const uint32_t* source_offsets;
    const ages_curve_value* source_curves;   /* or null */
    const uint32_t* source_curve_offsets;
    const uint32_t* source_curve_counts;
    const ages_transform* target_base_poses; /* LOCAL, for COPY_BASE_POSE; or null */
    const uint32_t* target_base_offsets;
    ages_transform* target_poses;            /* out */
    const uint32_t* target_offsets;
    ages_curve_value* target_curves;         /* out, or null */
    const uint32_t* target_curve_offsets;
    uint32_t* target_curve_counts;           /* out; capacity + 1 on overflow */
    uint32_t max_target_curves;
    uint32_t _pad0;
} ages_retarget_frame;
#define AGES_RETARGET_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_retarget_frame, 136);

/* Per-instance runtime overrides (MAIN). */
#define AGES_RETARGET_PARAM_OP_ENABLED 1  /* value 0/1 */
#define AGES_RETARGET_PARAM_OP_ALPHA   2  /* the op's top-level alpha */
#define AGES_RETARGET_PARAM_LOD        3  /* op_index ignored */
#define AGES_RETARGET_PARAM_SOURCE_SCALE 4 /* overrides SCALE_SOURCE scale */

/* ======================================================================== *
 *  Tools (MAIN; editor/offline)
 * ======================================================================== */
typedef struct ages_rig_auto_result {
    uint32_t size; uint32_t version;     /* AGES_RIG_AUTO_RESULT_VERSION */
    int32_t  template_index;             /* -1 = no template matched */
    float    score;                      /* 0..1; < 0.1 = no match */
    char     template_name[32];          /* our neutral template id, NUL-terminated */
    uint32_t chain_count; uint32_t goal_count;
    uint32_t missing_bone_count; uint32_t _pad0;
} ages_rig_auto_result;
#define AGES_RIG_AUTO_RESULT_VERSION 1u
AGES_ASSERT_SIZE(ages_rig_auto_result, 64);

#define AGES_CHAIN_MAP_EXACT 0
#define AGES_CHAIN_MAP_FUZZY 1               /* edit distance on normalized names */
typedef struct ages_chain_pair {
    int32_t target_chain;
    int32_t source_chain;                    /* -1 = unmapped */
} ages_chain_pair;
AGES_ASSERT_SIZE(ages_chain_pair, 8);

#define AGES_ALIGN_CHAIN_TO_CHAIN 0
#define AGES_ALIGN_MESH_TO_MESH   1          /* needs skin data; AGES_ERR_UNSUPPORTED in API 1.0 */
#define AGES_ALIGN_LOCAL_AXES     2
#define AGES_ALIGN_GLOBAL_AXES    3
#define AGES_ALIGN_SNAP_TO_GROUND 1u         /* flag */

typedef struct ages_retarget_bake_desc {
    uint32_t size; uint32_t version;     /* AGES_RETARGET_BAKE_DESC_VERSION */
    ages_asset_id retargeter;
    ages_asset_id source_clip;           /* an AGES_ASSET_CLIP registered with this library */
    ages_asset_id target_skeleton;       /* AGES_ASSET_SKELETON registered with this library */
    float    sample_rate;                /* 0 = the source clip's rate */
    int32_t  compression;                /* AGES_CLIP_COMPRESS_* */
    float    max_error;                  /* host units */
    float    shell_distance;             /* host units */
    int32_t  root_motion_bone;           /* target bone, AGES_ANIM_NO_BONE */
    int32_t  root_motion_mode;           /* AGES_ROOT_MOTION_* */
} ages_retarget_bake_desc;
#define AGES_RETARGET_BAKE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_retarget_bake_desc, 56);

/* settings_default kinds: AGES_RETARGET_SETTINGS_SOLVER | AGES_IK_SOLVER_* or
 * AGES_RETARGET_SETTINGS_OP | AGES_RETARGET_OP_*. */
#define AGES_RETARGET_SETTINGS_SOLVER 0x100
#define AGES_RETARGET_SETTINGS_OP     0x200

/* ======================================================================== *
 *  The function table
 * ======================================================================== */
typedef struct ages_retarget_api {
    uint32_t size; uint32_t version;     /* version = AGES_RETARGET_API_MINOR */

    /* -- assets: AGES_ASSET_SKELETON, _CLIP (for baking), _RIG, _RETARGETER -- */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags); /* MAIN */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);              /* MAIN */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out); /* READ */

    /* -- cooking (ANY) -- */
    ages_result (AGES_CALL *rig_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                      const ages_rig_desc* desc, const ages_writer* out);
    ages_result (AGES_CALL *retargeter_cook)(ages_plugin_ctx* ctx, const ages_retargeter_desc* desc,
                                             const ages_writer* out);

    /* -- rig queries (READ) -- */
    /* kind: 0 = goal, 1 = chain. Name lookups return AGES_ERR_NOT_FOUND. */
    ages_result (AGES_CALL *rig_find)(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind,
                                      uint32_t name_id, int32_t* out_index);
    ages_result (AGES_CALL *rig_name)(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind,
                                      uint32_t index, char* buf, uint32_t capacity);
    ages_result (AGES_CALL *rig_counts)(ages_plugin_ctx* ctx, ages_asset_id rig,
                                        uint32_t* goals, uint32_t* chains, uint32_t* solvers);

    /* -- tools (MAIN) -- */
    /* Characterize a skeleton against the built-in humanoid templates and write a
     * rig blob (chains, goals, a full-body solver) to rig_out. */
    ages_result (AGES_CALL *rig_auto_create)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                             ages_rig_auto_result* result, const ages_writer* rig_out);
    ages_result (AGES_CALL *chain_auto_map)(ages_plugin_ctx* ctx, ages_asset_id source_rig,
                                            ages_asset_id target_rig, int32_t mode,
                                            ages_chain_pair* out, uint32_t capacity, uint32_t* out_count);
    /* Compute a retarget pose for one side (AGES_RT_SOURCE/TARGET) that aligns it to
     * the other; outputs [bone_count] LOCAL rotation offsets and a root offset. */
    ages_result (AGES_CALL *pose_auto_align)(ages_plugin_ctx* ctx, ages_asset_id retargeter,
                                             int32_t side, int32_t method, uint32_t flags,
                                             ages_quat* out_rotation_offsets, uint32_t bone_count,
                                             ages_vec3* out_root_offset);
    /* Retarget a whole clip offline and write an AGES_ASSET_CLIP blob for the
     * target skeleton. Uses host parallel_for if available. */
    ages_result (AGES_CALL *bake_clip)(ages_plugin_ctx* ctx, const ages_retarget_bake_desc* desc,
                                       const ages_writer* out);

    /* -- IK instances -- */
    ages_result (AGES_CALL *ik_create)(ages_plugin_ctx* ctx, const ages_ik_instance_desc* desc,
                                       ages_ik_instance* out);                           /* MAIN */
    ages_result (AGES_CALL *ik_destroy)(ages_plugin_ctx* ctx, ages_ik_instance inst);    /* MAIN */
    /* MAIN. Replace one solver's settings at runtime (same kind). */
    ages_result (AGES_CALL *ik_set_solver)(ages_plugin_ctx* ctx, ages_ik_instance inst,
                                           uint32_t solver_index, const ages_rig_solver_desc* solver);
    void (AGES_CALL *ik_solve_range)(ages_plugin_ctx* ctx, const ages_ik_frame* frame,
                                     uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- retarget instances -- */
    ages_result (AGES_CALL *retarget_create)(ages_plugin_ctx* ctx, const ages_retarget_instance_desc* desc,
                                             ages_retarget_instance* out);               /* MAIN */
    ages_result (AGES_CALL *retarget_destroy)(ages_plugin_ctx* ctx, ages_retarget_instance inst); /* MAIN */
    ages_result (AGES_CALL *retarget_set_param)(ages_plugin_ctx* ctx, ages_retarget_instance inst,
                                                uint32_t op_index, int32_t param, float value); /* MAIN */
    void (AGES_CALL *retarget_run_range)(ages_plugin_ctx* ctx, const ages_retarget_frame* frame,
                                         uint32_t begin, uint32_t end, uint32_t worker_index); /* RANGE */

    /* -- settings (ANY, no context state; API 1.1) -- */
    /* Fills a settings struct of ages_retarget_defs.h with the 5.9 defaults in
     * the host's units and radians. kind: AGES_RETARGET_SETTINGS_SOLVER or _OP,
     * or'ed with the solver or op kind. `out` must start with its own size field
     * set by the caller; a shorter (older) struct gets its prefix. Bone fields
     * default to AGES_ANIM_NO_BONE and arrays to none. */
    ages_result (AGES_CALL *settings_default)(ages_plugin_ctx* ctx, int32_t kind, void* out);
} ages_retarget_api;
AGES_ASSERT_SIZE(ages_retarget_api, 8 + 8 * 21);

AGES_END_C

#endif /* AGES_RETARGET_H */
