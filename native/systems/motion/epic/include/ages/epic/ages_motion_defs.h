// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Classes/Animation/AnimNode_Inertialization.h, AnimNode_DeadBlending.h,
//   Engine/Plugins/Animation/PoseSearch/Source/Runtime/Public/PoseSearch/{PoseSearchSchema,PoseSearchDatabase,
//   PoseSearchFeatureChannel,PoseSearchFeatureChannel_Pose,PoseSearchFeatureChannel_Trajectory,
//   PoseSearchFeatureVectorHelper,AnimNode_MotionMatching}.h,
//   Engine/Plugins/Animation/BlendStack/Source/Runtime/Public/BlendStack/AnimNode_BlendStack.h,
//   Engine/Plugins/Animation/AnimationWarping/Source/Runtime/Public/BoneControllers/{AnimNode_OrientationWarping,
//   AnimNode_StrideWarping}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_motion_defs.h - settings and cook-input structs of the "motion" system,
// field for field from the 5.9 originals, as plain C. Lead-owned contract
// (docs/systems/animation/DESIGN.md section 5.3). Used through the pointer
// fields of ages_motion.h: ages_inertializer_desc.settings,
// ages_mm_character_desc.settings, ages_pose_warper_desc.{orientation,stride}_settings,
// and the desc arguments of schema_cook and database_cook.
//
// Conversions from the originals: engine X/Y/Z axes become AGES_AXIS_* (right,
// up, forward), degrees become radians, centimetres become host units (defaults
// below are quoted in the original units and converted with
// ages_space.meters_per_unit), booleans are uint32_t (0 or 1), bone and curve
// names become skeleton bone indices and ages_name_id values. Every top-level
// struct starts with size and version; a zero field takes the 5.9 default, and
// settings_default fills the defaults explicitly.
#ifndef AGES_EPIC_MOTION_DEFS_H
#define AGES_EPIC_MOTION_DEFS_H

#include "ages/ages_motion.h"

AGES_BEGIN_C

/* ======================================================================== *
 *  Inertialization and dead blending (AGES_MOTION_SETTINGS_INERTIALIZER)
 * ======================================================================== */
#define AGES_INERTIAL_METHOD_INERTIALIZE 0 /* per-bone quintic decay of the pose difference */
#define AGES_INERTIAL_METHOD_DEAD_BLEND  1 /* extrapolate the old pose, crossfade to the new */

typedef struct ages_inertializer_settings {
    uint32_t size; uint32_t version;     /* AGES_INERTIALIZER_SETTINGS_VERSION */
    int32_t  method;                     /* AGES_INERTIAL_METHOD_* */
    float    default_duration;           /* s, 0.25 */
    /* dead blending only */
    float    extrapolation_half_life;    /* s, 1.0 */
    float    extrapolation_half_life_min; /* s, 0.05 */
    float    extrapolation_half_life_max; /* s, 1.0 */
    float    max_translation_velocity;   /* host units/s (500 cm/s) */
    float    max_rotation_velocity;      /* rad/s (360 deg/s) */
    float    max_scale_velocity;         /* 1/s, 4 */
    float    max_curve_velocity;         /* 1/s, 100 */
    uint32_t linear_scales;              /* 0 */
    float    blend_time_multiplier;      /* 1 */
    int32_t  default_ease;               /* AGES_EASE_*, LINEAR */
} ages_inertializer_settings;
#define AGES_INERTIALIZER_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_inertializer_settings, 56);

/* ======================================================================== *
 *  Motion matching: schema cook input (schema_cook, AGES_MOTION_SETTINGS_MM_SCHEMA)
 * ======================================================================== */
#define AGES_MM_CH_POSITION   1  /* bone position at a time offset, relative to origin bone */
#define AGES_MM_CH_VELOCITY   2  /* bone velocity */
#define AGES_MM_CH_HEADING    3  /* a bone-local axis direction */
#define AGES_MM_CH_TRAJECTORY 4  /* root trajectory samples */
#define AGES_MM_CH_POSE       5  /* several bones at time 0 */
#define AGES_MM_CH_CURVE      6  /* an animation curve value */
#define AGES_MM_CH_PHASE      7  /* foot phase from contact events */
#define AGES_MM_CH_DISTANCE   8  /* distance to a clip event along the root path */
#define AGES_MM_CH_PADDING    9  /* zero-cost padding dimensions */
#define AGES_MM_CH_FILTER_CROSSED_LEGS 10 /* rejects poses with crossed legs (bone, origin_bone) */
#define AGES_MM_CH_GROUP     11  /* parent for sub-channels (weights multiply) */

/* Component stripping, in ages_space terms. */
#define AGES_MM_STRIP_NONE       0
#define AGES_MM_STRIP_HORIZONTAL 1  /* keep only the component along up */
#define AGES_MM_STRIP_VERTICAL   2  /* drop the component along up */

#define AGES_MM_QUERY_CHARACTER_POSE    0 /* query the live (host) pose */
#define AGES_MM_QUERY_CONTINUING_POSE   1 /* query the pose the current clip would play next */
#define AGES_MM_QUERY_CONTINUING_INTERP 2 /* interpolated continuing pose */

#define AGES_MM_BONE_VELOCITY 1u
#define AGES_MM_BONE_POSITION 2u
#define AGES_MM_BONE_ROTATION 4u
#define AGES_MM_BONE_PHASE    8u

#define AGES_MM_TRAJ_VELOCITY              1u
#define AGES_MM_TRAJ_POSITION              2u
#define AGES_MM_TRAJ_VELOCITY_DIRECTION    4u
#define AGES_MM_TRAJ_FACING                8u
#define AGES_MM_TRAJ_VELOCITY_HORIZONTAL  16u  /* on the plane normal to up */
#define AGES_MM_TRAJ_POSITION_HORIZONTAL  32u
#define AGES_MM_TRAJ_VELOCITY_DIR_HORIZONTAL 64u
#define AGES_MM_TRAJ_FACING_HORIZONTAL   128u

typedef struct ages_mm_bone {
    int32_t  bone;
    uint32_t features;                   /* AGES_MM_BONE_* */
    float    weight;                     /* 1 */
    uint32_t _pad0;
} ages_mm_bone;
AGES_ASSERT_SIZE(ages_mm_bone, 16);

typedef struct ages_mm_traj_sample {
    float    offset;                     /* s relative to now; negative = history */
    uint32_t features;                   /* AGES_MM_TRAJ_* */
    float    weight;                     /* 1 */
    uint32_t _pad0;
} ages_mm_traj_sample;
AGES_ASSERT_SIZE(ages_mm_traj_sample, 16);

#define AGES_MM_CHANNEL_NORMALIZE 1u     /* velocity/heading: use the direction only */
#define AGES_MM_CHANNEL_USE_HOST_QUERY 2u /* reserved: host supplies the value */

typedef struct ages_mm_channel_desc {
    int32_t  kind;                       /* AGES_MM_CH_* */
    int32_t  parent;                     /* index of a GROUP channel, -1 */
    float    weight;                     /* 1 */
    int32_t  stripping;                  /* AGES_MM_STRIP_* */
    int32_t  bone;                       /* AGES_ANIM_NO_BONE = root */
    int32_t  origin_bone;                /* AGES_ANIM_NO_BONE = root */
    float    sample_time_offset;         /* s */
    float    origin_time_offset;         /* s */
    int32_t  input_query_pose;           /* AGES_MM_QUERY_* */
    int32_t  heading_axis;               /* AGES_BONE_AXIS_* for HEADING */
    uint32_t name_id;                    /* curve name (CURVE) or event name (DISTANCE) */
    uint32_t count;                      /* bones (POSE) or samples (TRAJECTORY) */
    const ages_mm_bone* bones;
    const ages_mm_traj_sample* samples;
    uint32_t flags;                      /* AGES_MM_CHANNEL_* */
    uint32_t _pad0;
} ages_mm_channel_desc;
AGES_ASSERT_SIZE(ages_mm_channel_desc, 72);

#define AGES_MM_PREPROCESS_NONE      0
#define AGES_MM_PREPROCESS_NORMALIZE 1   /* default */

typedef struct ages_mm_schema_desc {
    uint32_t size; uint32_t version;     /* AGES_MM_SCHEMA_DESC_VERSION */
    float    sample_rate;                /* Hz, 30 */
    int32_t  preprocessor;               /* AGES_MM_PREPROCESS_* */
    const ages_mm_channel_desc* channels;
    uint32_t channel_count;
    int32_t  mirror_axis;                /* AGES_AXIS_*, RIGHT */
    const int32_t* mirror_bones;         /* [bone_count] mirror partner per bone (-1 = self), or null */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
} ages_mm_schema_desc;
#define AGES_MM_SCHEMA_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mm_schema_desc, 48);

/* ======================================================================== *
 *  Motion matching: database cook input (database_cook, AGES_MOTION_SETTINGS_MM_DATABASE)
 * ======================================================================== */
#define AGES_MM_SEARCH_BRUTE_FORCE 0
#define AGES_MM_SEARCH_PCA_KDTREE  1     /* default */
#define AGES_MM_SEARCH_VPTREE      2

#define AGES_MM_MIRROR_ORIGINAL 0
#define AGES_MM_MIRROR_MIRRORED 1
#define AGES_MM_MIRROR_BOTH     2

#define AGES_MM_ENTRY_DISABLE_RESELECTION 1u  /* never re-pick this clip while it plays */
#define AGES_MM_ENTRY_LOOP                2u  /* treat as looping even if the clip is not */

typedef struct ages_mm_db_entry {
    ages_asset_id clip;                  /* registered with this library */
    float    sample_start;               /* s; start == end == 0 = whole clip */
    float    sample_end;
    int32_t  mirror;                     /* AGES_MM_MIRROR_* */
    uint32_t flags;                      /* AGES_MM_ENTRY_* */
    uint32_t tag;                        /* ages_name_id for search filtering, 0 = none */
    uint32_t _pad0;
} ages_mm_db_entry;
AGES_ASSERT_SIZE(ages_mm_db_entry, 32);

typedef struct ages_mm_database_desc {
    uint32_t size; uint32_t version;     /* AGES_MM_DATABASE_DESC_VERSION */
    ages_asset_id schema;                /* registered AGES_ASSET_MM_SCHEMA */
    const ages_mm_db_entry* entries;
    uint32_t entry_count;
    int32_t  search_mode;                /* AGES_MM_SEARCH_* */
    uint32_t pca_components;             /* 4 */
    uint32_t kdtree_leaf_size;           /* 16 */
    uint32_t kdtree_query_neighbors;     /* 200 */
    float    continuing_pose_cost_bias;  /* -0.01 */
    float    base_cost_bias;             /* 0 */
    float    looping_cost_bias;          /* -0.005 */
    uint32_t flags;                      /* reserved, 0 */
    uint32_t _pad0;
} ages_mm_database_desc;
#define AGES_MM_DATABASE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_mm_database_desc, 64);

/* ======================================================================== *
 *  Motion matching: character settings (AGES_MOTION_SETTINGS_MM_CHARACTER)
 * ======================================================================== */
#define AGES_MM_CHAR_INERTIAL_BLEND 1u   /* blend pose switches inertially (else crossfade stack) */

typedef struct ages_mm_character_settings {
    uint32_t size; uint32_t version;     /* AGES_MM_CHARACTER_SETTINGS_VERSION */
    float    blend_time;                 /* s, 0.2 */
    uint32_t max_active_blends;          /* 4 */
    int32_t  ease;                       /* AGES_EASE_*, LINEAR */
    float    pose_jump_threshold_min;    /* s, 0 */
    float    pose_jump_threshold_max;    /* s, 0 */
    float    pose_reselect_history;      /* s, 0.3 */
    float    search_throttle_time;       /* s, 0 */
    float    play_rate_min;              /* 1 */
    float    play_rate_max;              /* 1 */
    uint32_t flags;                      /* AGES_MM_CHAR_* */
} ages_mm_character_settings;
#define AGES_MM_CHARACTER_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_mm_character_settings, 48);

/* ======================================================================== *
 *  Pose warping settings (AGES_MOTION_SETTINGS_ORIENTATION_WARP, _STRIDE_WARP)
 * ======================================================================== */
#define AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION 1u /* default on */
#define AGES_ORIENT_SCALE_BY_WEIGHT                   2u

typedef struct ages_orientation_warp_settings {
    uint32_t size; uint32_t version;     /* AGES_ORIENTATION_WARP_SETTINGS_VERSION */
    float    distributed_bone_orientation_alpha; /* 0.5 */
    float    rotation_interp_speed;      /* 10 */
    float    counter_compensate_interp_speed; /* 45 */
    float    max_correction;             /* rad, pi */
    float    max_root_motion_delta_to_compensate; /* rad, 45 deg */
    float    min_root_motion_speed;      /* host units/s (10 cm/s) */
    float    locomotion_angle_delta_threshold; /* rad, 90 deg */
    uint32_t flags;                      /* AGES_ORIENT_* */
} ages_orientation_warp_settings;
#define AGES_ORIENTATION_WARP_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_orientation_warp_settings, 40);

#define AGES_STRIDE_ORIENT_TO_FLOOR       1u /* default on */
#define AGES_STRIDE_COMPENSATE_IK_BY_THIGH 2u /* default on */
#define AGES_STRIDE_CLAMP_IK_BY_FK        4u /* default on */
#define AGES_STRIDE_DISABLE_NO_ROOT_MOTION 8u /* default on */

typedef struct ages_stride_warp_settings {
    uint32_t size; uint32_t version;     /* AGES_STRIDE_WARP_SETTINGS_VERSION */
    float    stride_scale_min;           /* clamp, 0 */
    float    stride_scale_max;           /* clamp, 10 */
    uint32_t flags;                      /* AGES_STRIDE_* */
    uint32_t _pad0;
} ages_stride_warp_settings;
#define AGES_STRIDE_WARP_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_stride_warp_settings, 24);

AGES_END_C

#endif /* AGES_EPIC_MOTION_DEFS_H */
