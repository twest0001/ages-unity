// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Public/Rig/Solvers/{IKRigFullBodyIK,IKRigLimbSolver,
//   IKRigPoleSolver,IKRigBodyMoverSolver,IKRigSetTransform,IKRigStretchLimb}.h,
//   Engine/Plugins/Experimental/FullBodyIK/Source/PBIK/Public/PBIK_Shared.h, Public/Core/PBIKSolver.h,
//   Engine/Plugins/Animation/IKRig/Source/IKRig/Public/Retargeter/RetargetOps/{ScaleSourceOp,PelvisMotionOp,
//   FKChainsOp,IKChainsOp,RunIKRigOp,RootMotionGeneratorOp,PinBoneOp,SpeedPlantingOp,StrideWarpingOp,
//   FloorConstraintOp,BlendToSourceOp,OffsetGoalsOp,ScaleGoalsOp,StretchChainOp,AlignPoleVectorOp,
//   AdditivePoseOp,CopyBasePoseOp,CurveRemapOp,FilterBoneOp,RetargetPoseOp}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_retarget_defs.h - IK solver and retarget op settings of the "retarget"
// system, field for field from the 5.9 originals, as plain C. Lead-owned
// contract (docs/systems/animation/DESIGN.md section 5.2). Used through the
// `settings` pointers of ages_rig_solver_desc and ages_retarget_op_desc in
// ages_retarget.h, by solver kind (AGES_IK_SOLVER_*) and op kind
// (AGES_RETARGET_OP_*).
//
// Settings mirror the 5.9 settings one to one, except that
//   - engine X/Y/Z component axes become AGES_AXIS_* (right/up/forward) arrays;
//   - Euler "rotator" offsets become quaternions in MODEL or bone-local space;
//   - degrees become radians and centimetres become host units (defaults quoted
//     below are scaled by 0.01 / meters_per_unit);
//   - names become bone indices (skeleton order) or chain/goal names at cook time.
// Every top-level struct starts with size and version; settings_default fills
// the 5.9 defaults.
#ifndef AGES_EPIC_RETARGET_DEFS_H
#define AGES_EPIC_RETARGET_DEFS_H

#include "ages/ages_retarget.h"

AGES_BEGIN_C

/* ======================================================================== *
 *  IK solver settings (ages_rig_solver_desc.settings)
 * ======================================================================== */
/* ---- full-body IK (position-based rigid-body solver) ---------------------- */
#define AGES_FBIK_ROOT_PREPULL      0    /* root moves/rotates toward the goals first (default) */
#define AGES_FBIK_ROOT_PIN_TO_INPUT 1    /* root stays at the input pose */
#define AGES_FBIK_ROOT_FREE         2    /* root is a normal body */

#define AGES_FBIK_LIMIT_FREE    0
#define AGES_FBIK_LIMIT_LIMITED 1
#define AGES_FBIK_LIMIT_LOCKED  2

typedef struct ages_fbik_goal_settings {
    uint32_t goal;                       /* index into the rig's goals */
    int32_t  chain_depth;                /* 0 = to the root */
    float    strength_alpha;             /* 1 */
    float    pull_chain_alpha;           /* 1 */
    float    pin_rotation;               /* 1 */
    uint32_t _pad0;
} ages_fbik_goal_settings;
AGES_ASSERT_SIZE(ages_fbik_goal_settings, 24);

typedef struct ages_fbik_bone_settings {
    int32_t  bone;
    float    rotation_stiffness;         /* 0..1, default 0 */
    float    position_stiffness;         /* 0..1, default 0 */
    int32_t  limit_type[3];              /* AGES_FBIK_LIMIT_* about the bone's local x, y, z */
    float    limit_min[3];               /* radians */
    float    limit_max[3];               /* radians */
    uint32_t use_preferred_angles;
    float    preferred_angles[3];        /* radians: roll(x), pitch(y), yaw(z) as in euler_bone_local;
                                          * x and y are left-handed, z right-handed */
} ages_fbik_bone_settings;
AGES_ASSERT_SIZE(ages_fbik_bone_settings, 64);

typedef struct ages_fbik_settings {
    uint32_t size; uint32_t version;     /* AGES_FBIK_SETTINGS_VERSION */
    int32_t  root_bone;
    uint32_t iterations;                 /* 20 */
    uint32_t sub_iterations;             /* 0 */
    float    mass_multiplier;            /* 1 */
    uint32_t allow_stretch;              /* 0 */
    int32_t  root_behavior;              /* AGES_FBIK_ROOT_* */
    float    prepull_rotation_alpha;     /* 0 */
    float    prepull_rotation_axis_alpha[3]; /* AGES_AXIS_*, 1 each */
    float    prepull_position_alpha;     /* 1 */
    float    prepull_position_axis_alpha[3]; /* AGES_AXIS_*, 1 each */
    float    pull_chain_alpha;           /* 1 (global) */
    float    max_angle;                  /* radians, 30 deg */
    float    over_relaxation;            /* 1.3 */
    uint32_t goal_count;
    const ages_fbik_goal_settings* goals;
    const ages_fbik_bone_settings* bones;
    uint32_t bone_count;
    uint32_t _pad0;
} ages_fbik_settings;
#define AGES_FBIK_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_fbik_settings, 104);

/* ---- the other solvers ------------------------------------------------------ */
typedef struct ages_limb_solver_settings {
    uint32_t size; uint32_t version;     /* AGES_LIMB_SOLVER_SETTINGS_VERSION */
    int32_t  start_bone;
    int32_t  end_bone;
    uint32_t goal;
    float    reach_precision;            /* host units (0.01 cm in docs) */
    int32_t  hinge_axis;                 /* AGES_BONE_AXIS_*, NONE */
    uint32_t max_iterations;             /* 12 */
    uint32_t enable_limit;               /* 0 */
    float    min_rotation_angle;         /* radians, 15 deg */
    uint32_t average_pull;               /* 1 */
    float    pull_distribution;          /* 0.5 */
    float    reach_step_alpha;           /* 0.7 */
    uint32_t enable_twist_correction;    /* 0 */
    int32_t  twist_forward_axis;         /* AGES_BONE_AXIS_*, Y */
    uint32_t _pad0;
} ages_limb_solver_settings;
#define AGES_LIMB_SOLVER_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_limb_solver_settings, 64);

typedef struct ages_pole_solver_settings {
    uint32_t size; uint32_t version;     /* AGES_POLE_SOLVER_SETTINGS_VERSION */
    int32_t  start_bone;
    int32_t  end_bone;
    uint32_t aim_at_goal;
    float    alpha;                      /* 1 */
} ages_pole_solver_settings;
#define AGES_POLE_SOLVER_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_pole_solver_settings, 24);

typedef struct ages_goal_influence {
    uint32_t goal;
    float    influence;                  /* 1 */
} ages_goal_influence;
AGES_ASSERT_SIZE(ages_goal_influence, 8);

typedef struct ages_body_mover_settings {
    uint32_t size; uint32_t version;     /* AGES_BODY_MOVER_SETTINGS_VERSION */
    int32_t  start_bone;
    float    position_alpha;             /* 1 */
    float    position_alpha_positive[3]; /* AGES_AXIS_*, 1 each */
    float    position_alpha_negative[3]; /* AGES_AXIS_*, 1 each */
    float    rotation_alpha;             /* 1 */
    float    rotation_axis_alpha[3];     /* AGES_AXIS_*, 1 each */
    uint32_t goal_count;
    uint32_t _pad0;
    const ages_goal_influence* goals;
} ages_body_mover_settings;
#define AGES_BODY_MOVER_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_body_mover_settings, 72);

typedef struct ages_set_transform_settings {
    uint32_t size; uint32_t version;     /* AGES_SET_TRANSFORM_SETTINGS_VERSION */
    uint32_t goal;
    int32_t  bone;
    float    position_alpha;             /* 1 */
    float    rotation_alpha;             /* 1 */
    float    alpha;                      /* 1 */
    uint32_t propagate_to_children;      /* 1 */
} ages_set_transform_settings;
#define AGES_SET_TRANSFORM_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_set_transform_settings, 32);

#define AGES_STRETCH_SQUASH_NONE    0
#define AGES_STRETCH_SQUASH_UNIFORM 1
#define AGES_STRETCH_SQUASH_BULGE   2
#define AGES_STRETCH_ROTATE_NONE           0
#define AGES_STRETCH_ROTATE_ORIENT_TO_GOAL 1

typedef struct ages_stretch_limb_settings {
    uint32_t size; uint32_t version;     /* AGES_STRETCH_LIMB_SETTINGS_VERSION */
    int32_t  start_bone;
    int32_t  end_bone;
    uint32_t goal;
    uint32_t enable_stretching;          /* 1 */
    float    max_stretch_distance;       /* host units, < 0 = unlimited (-1) */
    float    stretch_start_percent;      /* 0.95 */
    int32_t  rotation_mode;              /* AGES_STRETCH_ROTATE_*, ORIENT_TO_GOAL */
    float    rotate_end_bone_with_goal;  /* 1 */
    uint32_t iterations;                 /* 8 */
    int32_t  squash_mode;                /* AGES_STRETCH_SQUASH_*, UNIFORM */
    float    squash_strength;            /* 50 */
    ages_vec3 squash_direction;          /* bone-local; (0,0,0) = each bone's current bend direction
                                          * (5.9 default) */
} ages_stretch_limb_settings;
#define AGES_STRETCH_LIMB_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_stretch_limb_settings, 64);

/* ======================================================================== *
 *  Retarget op settings (ages_retarget_op_desc.settings)
 * ======================================================================== */
/* ---- op settings (defaults in comments) ---------------------------------- */
#define AGES_RT_PIVOT_ORIGIN 0
#define AGES_RT_PIVOT_BONE   1
typedef struct ages_rt_scale_source_settings {
    uint32_t size; uint32_t version;
    float    scale;                      /* 1 */
    int32_t  pivot;                      /* AGES_RT_PIVOT_*, ORIGIN */
    int32_t  pivot_bone;                 /* source bone */
    uint32_t project_pivot_to_floor;     /* 0 */
} ages_rt_scale_source_settings;
AGES_ASSERT_SIZE(ages_rt_scale_source_settings, 24);

typedef struct ages_rt_pelvis_motion_settings {
    uint32_t size; uint32_t version;
    int32_t  source_pelvis;
    int32_t  target_pelvis;
    float    blend_to_absolute[3];       /* AGES_AXIS_*, 0 each */
    float    floor_constraint_weight;    /* 0 */
    float    source_crotch_offset;       /* host units, 0 */
    float    target_crotch_offset;       /* host units, 0 */
    uint32_t use_ground_falloff;         /* 0 */
    float    ground_falloff_height_percent; /* 0.9 */
    float    rotation_alpha;             /* 1 */
    ages_quat rotation_offset_local;     /* identity */
    ages_quat rotation_offset_global;    /* identity */
    float    translation_alpha;          /* 1 */
    ages_vec3 translation_offset_local;  /* 0 */
    ages_vec3 translation_offset_global; /* MODEL, 0 */
    float    blend_to_source_translation; /* 0 */
    float    blend_to_source_weights[3]; /* AGES_AXIS_*, 1 each */
    float    scale_horizontal;           /* 1 */
    float    scale_vertical;             /* 1 */
    float    affect_ik_horizontal;       /* 1 */
    float    affect_ik_vertical;         /* 0 */
} ages_rt_pelvis_motion_settings;
AGES_ASSERT_SIZE(ages_rt_pelvis_motion_settings, 144);

#define AGES_RT_FK_ROT_NONE               0
#define AGES_RT_FK_ROT_INTERPOLATED       1  /* default */
#define AGES_RT_FK_ROT_ONE_TO_ONE         2
#define AGES_RT_FK_ROT_ONE_TO_ONE_REVERSED 3
#define AGES_RT_FK_ROT_MATCH_CHAIN        4
#define AGES_RT_FK_ROT_MATCH_SCALED_CHAIN 5
#define AGES_RT_FK_ROT_COPY_LOCAL         6
#define AGES_RT_FK_POS_NONE               0  /* default */
#define AGES_RT_FK_POS_GLOBALLY_SCALED    1
#define AGES_RT_FK_POS_ABSOLUTE           2
#define AGES_RT_FK_POS_STRETCH_UNIFORM    3
#define AGES_RT_FK_POS_STRETCH_NONUNIFORM 4
#define AGES_RT_FK_POS_ORIENT_AND_SCALE   5
typedef struct ages_rt_fk_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 1 */
    int32_t  rotation_mode;              /* AGES_RT_FK_ROT_* */
    float    rotation_alpha;             /* 1 */
    int32_t  translation_mode;           /* AGES_RT_FK_POS_* */
    float    translation_alpha;          /* 1 */
    uint32_t _pad0;
} ages_rt_fk_chain;
AGES_ASSERT_SIZE(ages_rt_fk_chain, 32);
typedef struct ages_rt_fk_chains_settings {
    uint32_t size; uint32_t version;
    const ages_rt_fk_chain* chains;      /* chains not listed use the defaults */
    uint32_t chain_count; uint32_t _pad0;
} ages_rt_fk_chains_settings;
AGES_ASSERT_SIZE(ages_rt_fk_chains_settings, 24);

typedef struct ages_rt_ik_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 1 */
    float    blend_to_source;            /* 0 */
    float    blend_to_source_translation; /* 1 */
    float    blend_to_source_rotation;   /* 0 */
    float    blend_to_source_weights[3]; /* AGES_AXIS_*, 1 each */
    uint32_t apply_pelvis_offset_to_source_goals; /* 0 */
    ages_vec3 static_offset;             /* MODEL, 0 */
    ages_vec3 static_local_offset;       /* goal-local, 0 */
    ages_quat static_rotation_offset;    /* identity */
    float    scale_vertical;             /* 1 */
    float    extension;                  /* 1 */
} ages_rt_ik_chain;
AGES_ASSERT_SIZE(ages_rt_ik_chain, 88);
typedef struct ages_rt_ik_chains_settings {
    uint32_t size; uint32_t version;
    const ages_rt_ik_chain* chains;
    uint32_t chain_count; uint32_t _pad0;
} ages_rt_ik_chains_settings;
AGES_ASSERT_SIZE(ages_rt_ik_chains_settings, 24);

typedef struct ages_rt_run_ik_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 1 */
    float    chain_position_alpha;       /* 1 */
    float    chain_rotation_alpha;       /* 1 */
    uint32_t override_goal_alpha;        /* 0 */
    float    final_position_alpha;       /* 1 */
    float    final_rotation_alpha;       /* 1 */
} ages_rt_run_ik_chain;
AGES_ASSERT_SIZE(ages_rt_run_ik_chain, 32);
typedef struct ages_rt_run_ik_settings {
    uint32_t size; uint32_t version;
    ages_asset_id rig;                   /* rig whose solvers run; 0 = the target rig */
    const ages_rt_run_ik_chain* chains;
    uint32_t chain_count; uint32_t _pad0;
} ages_rt_run_ik_settings;
AGES_ASSERT_SIZE(ages_rt_run_ik_settings, 32);

#define AGES_RT_ROOT_FROM_SOURCE_ROOT  0  /* default */
#define AGES_RT_ROOT_FROM_TARGET_PELVIS 1
#define AGES_RT_ROOT_HEIGHT_FROM_SOURCE 0 /* default */
#define AGES_RT_ROOT_HEIGHT_SNAP_GROUND 1
typedef struct ages_rt_root_motion_settings {
    uint32_t size; uint32_t version;
    int32_t  source_root;
    int32_t  target_root;
    int32_t  root_motion_source;         /* AGES_RT_ROOT_FROM_* */
    int32_t  target_pelvis;
    uint32_t rotate_with_pelvis;         /* 0 */
    int32_t  height_source;              /* AGES_RT_ROOT_HEIGHT_* */
    ages_transform global_offset;        /* identity */
    uint32_t maintain_offset_from_pelvis; /* 1 */
    uint32_t propagate_to_non_retargeted_children; /* 1 */
} ages_rt_root_motion_settings;
AGES_ASSERT_SIZE(ages_rt_root_motion_settings, 88);

#define AGES_RT_PIN_POS_COPY_GLOBAL                0 /* default */
#define AGES_RT_PIN_POS_COPY_LOCAL                 1
#define AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_OFFSET 2
#define AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_SCALED 3
#define AGES_RT_PIN_POS_COPY_GLOBAL_KEEP_OFFSET    4
#define AGES_RT_PIN_ROT_COPY_GLOBAL                0 /* default */
#define AGES_RT_PIN_ROT_KEEP_OFFSET                1
typedef struct ages_rt_bone_pair {
    int32_t copy_from;                   /* bone on the copy_from_skeleton side */
    int32_t copy_to;                     /* target bone */
} ages_rt_bone_pair;
AGES_ASSERT_SIZE(ages_rt_bone_pair, 8);
typedef struct ages_rt_pin_bone_settings {
    uint32_t size; uint32_t version;
    const ages_rt_bone_pair* pairs;
    uint32_t pair_count;
    int32_t  copy_from_skeleton;         /* AGES_RT_SOURCE / AGES_RT_TARGET (default TARGET) */
    uint32_t copy_translation;           /* 1 */
    int32_t  translation_mode;           /* AGES_RT_PIN_POS_* */
    uint32_t copy_rotation;              /* 1 */
    int32_t  rotation_mode;              /* AGES_RT_PIN_ROT_* */
    uint32_t copy_scale;                 /* 1 */
    uint32_t propagate_to_children;      /* 0 */
    ages_transform global_offset;        /* identity */
    ages_transform local_offset;         /* identity */
} ages_rt_pin_bone_settings;
AGES_ASSERT_SIZE(ages_rt_pin_bone_settings, 144);

#define AGES_RT_PLANT_SPRING       0     /* default */
#define AGES_RT_PLANT_MOVE_TOWARDS 1
typedef struct ages_rt_speed_plant_chain {
    const char* target_chain;
    float    alpha;                      /* 1 */
    uint32_t speed_curve;                /* ages_name_id of the source speed curve */
} ages_rt_speed_plant_chain;
AGES_ASSERT_SIZE(ages_rt_speed_plant_chain, 16);
typedef struct ages_rt_speed_planting_settings {
    uint32_t size; uint32_t version;
    const ages_rt_speed_plant_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
    float    speed_threshold;            /* host units/s (15 cm/s) */
    int32_t  blend_method;               /* AGES_RT_PLANT_* */
    float    max_blend_speed;            /* host units/s (900 cm/s) */
    float    time_to_max_speed;          /* s, 0.2 */
    float    arrival_speed_gain;         /* 10 */
    float    spring_strength;            /* 3 */
    float    stiffness;                  /* 250 */
    uint32_t _pad0;
} ages_rt_speed_planting_settings;
AGES_ASSERT_SIZE(ages_rt_speed_planting_settings, 56);

#define AGES_RT_WARP_DIR_GOALS     0     /* default */
#define AGES_RT_WARP_DIR_CHAIN     1
#define AGES_RT_WARP_DIR_ROOT_BONE 2     /* the character's forward is ages_space.forward
                                          * rotated by the root bone */
typedef struct ages_rt_stride_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 1 */
    float    alpha;                      /* 1 */
} ages_rt_stride_chain;
AGES_ASSERT_SIZE(ages_rt_stride_chain, 16);
typedef struct ages_rt_stride_warping_settings {
    uint32_t size; uint32_t version;
    const ages_rt_stride_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
    int32_t  direction_source;           /* AGES_RT_WARP_DIR_* */
    uint32_t _pad0;
    const char* direction_chain;         /* for AGES_RT_WARP_DIR_CHAIN */
    float    warp_forwards;              /* 1 */
    float    sideways_offset;            /* host units, 0 */
    float    warp_splay;                 /* 1 */
    uint32_t _pad1;
} ages_rt_stride_warping_settings;
AGES_ASSERT_SIZE(ages_rt_stride_warping_settings, 56);

typedef struct ages_rt_floor_toe {
    int32_t  bone;
    float    length;                     /* host units (4 cm) */
    float    yaw_offset;                 /* radians, 0 */
    float    vertical_offset;            /* host units, 0 */
} ages_rt_floor_toe;
AGES_ASSERT_SIZE(ages_rt_floor_toe, 16);
typedef struct ages_rt_floor_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 0 */
    float    alpha;                      /* 1 */
    float    maintain_height_offset;     /* 0 */
    uint32_t use_foot;                   /* 0 */
    uint32_t use_toes;                   /* 0 */
    float    foot_medial_offset;         /* host units (10 cm) */
    float    foot_lateral_offset;        /* (10 cm) */
    float    foot_heel_offset;           /* (10 cm) */
    float    foot_toe_offset;            /* (10 cm) */
    float    foot_vertical_offset;       /* 0 */
    float    toes_alpha;                 /* 1 */
    float    toes_responsiveness;        /* 0.02 */
    float    toes_cutoff_frequency;      /* Hz, 8 */
    float    toes_velocity_cutoff_frequency; /* Hz, 1 */
    uint32_t toe_count;
    uint32_t _pad0;
    const ages_rt_floor_toe* toes;
} ages_rt_floor_chain;
AGES_ASSERT_SIZE(ages_rt_floor_chain, 80);
typedef struct ages_rt_floor_constraint_settings {
    uint32_t size; uint32_t version;
    const ages_rt_floor_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
    float    height_falloff_offset;      /* host units (8 cm) */
    float    height_falloff_distance;    /* host units (20 cm) */
} ages_rt_floor_constraint_settings;
AGES_ASSERT_SIZE(ages_rt_floor_constraint_settings, 32);

typedef struct ages_rt_blend_chain {
    const char* target_chain;
    float    blend_to_source;            /* 0 */
    float    translation_alpha;          /* 1 */
    float    rotation_alpha;             /* 0 */
    float    translation_axis_alpha[3];  /* AGES_AXIS_*, 1 each */
    float    apply_pelvis_offset;        /* 0 */
    uint32_t _pad0;
} ages_rt_blend_chain;
AGES_ASSERT_SIZE(ages_rt_blend_chain, 40);
typedef struct ages_rt_blend_to_source_settings {
    uint32_t size; uint32_t version;
    const ages_rt_blend_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
} ages_rt_blend_to_source_settings;
AGES_ASSERT_SIZE(ages_rt_blend_to_source_settings, 24);

typedef struct ages_rt_offset_chain {
    const char* target_chain;
    float    alpha;                      /* 1 */
    ages_vec3 global_translation;        /* MODEL */
    ages_vec3 local_translation;         /* goal-local */
    ages_quat global_rotation;           /* identity */
    ages_quat local_rotation;            /* identity */
    uint32_t _pad0;
} ages_rt_offset_chain;
AGES_ASSERT_SIZE(ages_rt_offset_chain, 72);
typedef struct ages_rt_offset_goals_settings {
    uint32_t size; uint32_t version;
    const ages_rt_offset_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
    float    translation_alpha;          /* 1 */
    float    rotation_alpha;             /* 1 */
} ages_rt_offset_goals_settings;
AGES_ASSERT_SIZE(ages_rt_offset_goals_settings, 32);

typedef struct ages_rt_scale_chain {
    const char* target_chain;
    float    scale_vertical;             /* 1 */
    float    scale_horizontal;           /* 1 */
    float    scale_along_chain;          /* 1 */
    uint32_t _pad0;
} ages_rt_scale_chain;
AGES_ASSERT_SIZE(ages_rt_scale_chain, 24);
typedef struct ages_rt_scale_goals_settings {
    uint32_t size; uint32_t version;
    const ages_rt_scale_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
} ages_rt_scale_goals_settings;
AGES_ASSERT_SIZE(ages_rt_scale_goals_settings, 24);

typedef struct ages_rt_stretch_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 0 */
    float    match_source_length;        /* 0 */
    float    scale_chain_length;         /* 1 */
    uint32_t _pad0;
} ages_rt_stretch_chain;
AGES_ASSERT_SIZE(ages_rt_stretch_chain, 24);
typedef struct ages_rt_stretch_chain_settings {
    uint32_t size; uint32_t version;
    const ages_rt_stretch_chain* chains;
    uint32_t chain_count; uint32_t _pad0;
} ages_rt_stretch_chain_settings;
AGES_ASSERT_SIZE(ages_rt_stretch_chain_settings, 24);

typedef struct ages_rt_pole_chain {
    const char* target_chain;
    uint32_t enabled;                    /* 0 */
    float    align_alpha;                /* 1 */
    float    static_angular_offset;      /* radians, 0 */
    uint32_t maintain_offset;            /* 0 */
} ages_rt_pole_chain;
AGES_ASSERT_SIZE(ages_rt_pole_chain, 24);
typedef struct ages_rt_align_pole_settings {
    uint32_t size; uint32_t version;
    const ages_rt_pole_chain* chains;
    uint32_t chain_count;
    float    alpha;                      /* 1 */
} ages_rt_align_pole_settings;
AGES_ASSERT_SIZE(ages_rt_align_pole_settings, 24);

typedef struct ages_rt_additive_pose_settings {
    uint32_t size; uint32_t version;
    const char* pose;                    /* a target retarget pose name */
    float    alpha;                      /* 1 */
    int32_t  pelvis_bone;                /* target */
} ages_rt_additive_pose_settings;
AGES_ASSERT_SIZE(ages_rt_additive_pose_settings, 24);

/* Copies the frame's target base pose (ages_retarget_frame.target_base_poses)
 * into the output before the other ops. */
typedef struct ages_rt_copy_base_pose_settings {
    uint32_t size; uint32_t version;
    uint32_t copy_base_pose;             /* 1 */
    int32_t  copy_from_start;            /* target bone, AGES_ANIM_NO_BONE = whole skeleton */
    const int32_t* exclude_bones;
    uint32_t exclude_count; uint32_t _pad0;
} ages_rt_copy_base_pose_settings;
AGES_ASSERT_SIZE(ages_rt_copy_base_pose_settings, 32);

typedef struct ages_rt_curve_pair {
    uint32_t source_curve;               /* ages_name_id */
    uint32_t target_curve;
} ages_rt_curve_pair;
AGES_ASSERT_SIZE(ages_rt_curve_pair, 8);
typedef struct ages_rt_curve_remap_settings {
    uint32_t size; uint32_t version;
    uint32_t copy_all_source_curves;     /* 1 */
    uint32_t remap_curves;               /* 1 */
    const ages_rt_curve_pair* pairs;
    uint32_t pair_count; uint32_t _pad0;
} ages_rt_curve_remap_settings;
AGES_ASSERT_SIZE(ages_rt_curve_remap_settings, 32);

/* One Euro rotation filter on target bones. */
typedef struct ages_rt_filter_bone_settings {
    uint32_t size; uint32_t version;
    const int32_t* bones;                /* target bones */
    uint32_t bone_count;
    float    alpha;                      /* 1 */
    float    responsiveness;             /* 0.5 */
    float    cutoff_frequency;           /* Hz, 1.5 */
    float    velocity_cutoff_frequency;  /* Hz, 20 */
    uint32_t reset_on_playback;          /* 1: reset when ages_retarget_frame flags RESET */
} ages_rt_filter_bone_settings;
AGES_ASSERT_SIZE(ages_rt_filter_bone_settings, 40);

typedef struct ages_rt_retarget_pose_settings {
    uint32_t size; uint32_t version;
    const char* source_pose;             /* null = keep the current source pose */
    const char* target_pose;             /* null = keep the current target pose */
} ages_rt_retarget_pose_settings;
AGES_ASSERT_SIZE(ages_rt_retarget_pose_settings, 24);

AGES_END_C

#endif /* AGES_EPIC_RETARGET_DEFS_H */
