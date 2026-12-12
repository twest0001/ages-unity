// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/DefaultMovementSet/Settings/CommonLegacyMovementSettings.h,
//   .../Settings/StanceSettings.h, .../Modes/{WalkingMode,FallingMode,FlyingMode,NavWalkingMode}.h,
//   .../LayeredMoves/{BasicLayeredMoves,LaunchMove,MultiJumpLayeredMove}.h, .../InstantMovementEffects/BasicInstantMovementEffects.h,
//   .../MovementModifiers/{StanceModifier,InstancedStanceModifier}.h, Public/LayeredMove.h, Public/MoveLibrary/MovementUtilsTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ages_move_defs.h - settings and parameter structs of the "move" system, field
// for field from the 5.9 originals, as plain C. Lead-owned contract
// (docs/systems/move/DESIGN.md section 5). Used through the (pointer, size)
// fields of ages_move.h: ages_move_mode_desc.settings,
// ages_move_set_desc.{common,stance}_settings and ages_move_command.params.
//
// Conversions from the originals (DESIGN section 8): lengths are host units,
// angles radians, times seconds, booleans uint32_t (0 or 1), FName -> name id
// (ages_name_id), FRotator -> quaternion or direction in host space, UCurve* ->
// curve id of the movement set (0 = none), AActor references -> host body id.
// Every struct starts with size and version (set both before use);
// settings_default fills the 5.9 defaults, converted from centimetres with the
// host's ages_space.meters_per_unit. Defaults below are quoted in the original
// units.
#ifndef AGES_EPIC_MOVE_DEFS_H
#define AGES_EPIC_MOVE_DEFS_H

#include "ages/ages_move.h"

AGES_BEGIN_C

#define AGES_MOVE_DEFS_VERSION 1u /* version field of every struct below */

/* ---- shared settings (CommonLegacyMovementSettings) ------------------------ */
typedef struct ages_move_common_settings {
    uint32_t size; uint32_t version;
    uint32_t should_remain_vertical;       /* true */
    uint32_t ground_mode;                  /* "walking" */
    uint32_t air_mode;                     /* "falling" */
    uint32_t swimming_mode;                /* "swimming" */
    float max_walk_slope_cos;              /* 0.71 */
    float floor_sweep_distance;            /* 40 cm */
    uint32_t use_flat_base_for_floor_checks; /* true */
    float perch_radius_threshold;          /* 0 cm */
    float max_step_height;                 /* 40 cm */
    float max_speed;                       /* 800 cm/s */
    uint32_t use_acceleration_for_velocity_move; /* true */
    float ground_friction;                 /* 8 */
    float braking_friction;                /* 8 */
    float braking_friction_factor;         /* 2 */
    uint32_t use_separate_braking_friction; /* as 5.9 */
    float deceleration;                    /* 4000 cm/s^2 */
    float acceleration;                    /* 4000 cm/s^2 */
    float turning_rate;                    /* 500 deg/s -> rad/s */
    float turning_boost;                   /* 8 */
    uint32_t ignore_base_rotation;         /* false */
    float jump_upwards_speed;              /* 500 cm/s */
    float swimming_start_immersion_depth;  /* 64.5 cm (milestone 4) */
    float swimming_ideal_immersion_depth;  /* 51.66 cm */
    float swimming_stop_immersion_depth;   /* 39.9 cm */
    /* AGES addition, not in 5.9: true = a partial move input settles at that
     * fraction of top speed. false = the 5.9 turning rule, which scales the
     * velocity by the input's length each tick, so anything below about 0.9
     * settles far lower than proportional. */
    uint32_t analog_speed_proportional;    /* true */
} ages_move_common_settings;
AGES_ASSERT_SIZE(ages_move_common_settings, 108);

/* ---- stance (StanceSettings) ---------------------------------------------- */
typedef struct ages_move_stance_settings {
    uint32_t size; uint32_t version;
    float crouching_max_acceleration;      /* 2000 cm/s^2 */
    float crouching_max_speed;             /* 200 cm/s */
    float crouch_half_height;              /* 55 cm */
    float crouched_eye_height;             /* 50 cm */
} ages_move_stance_settings;
AGES_ASSERT_SIZE(ages_move_stance_settings, 24);

/* ---- mode settings ---------------------------------------------------------- */
/* EStaticFloorCheckPolicy */
#define AGES_MOVE_FLOOR_CHECK_ALWAYS          0
#define AGES_MOVE_FLOOR_CHECK_ON_DYNAMIC_BASE 1

typedef struct ages_move_walking_settings {
    uint32_t size; uint32_t version;
    int32_t floor_check_policy;            /* ON_DYNAMIC_BASE: floor test while standing still */
    uint32_t _pad0;
} ages_move_walking_settings;
AGES_ASSERT_SIZE(ages_move_walking_settings, 16);

typedef struct ages_move_falling_settings {
    uint32_t size; uint32_t version;
    uint32_t cancel_vertical_speed_on_landing; /* true */
    float air_control_percentage;          /* 0.4 */
    float falling_deceleration;            /* 200 cm/s^2 */
    float falling_lateral_friction;        /* 0 */
    float over_terminal_speed_falling_deceleration; /* 800 cm/s^2 */
    float terminal_movement_plane_speed;   /* 1500 cm/s */
    uint32_t should_clamp_terminal_vertical_speed; /* true */
    float vertical_falling_deceleration;   /* 4000 cm/s^2 */
    float terminal_vertical_speed;         /* 2000 cm/s */
    uint32_t _pad0;
} ages_move_falling_settings;
AGES_ASSERT_SIZE(ages_move_falling_settings, 48);

typedef struct ages_move_flying_settings {
    uint32_t size; uint32_t version;
    uint32_t respect_distance_over_walkable_surfaces; /* false */
    uint32_t _pad0;
} ages_move_flying_settings;
AGES_ASSERT_SIZE(ages_move_flying_settings, 16);

/* EProjectNavMeshToGeometryBehavior */
#define AGES_MOVE_NAV_PROJECT_CLOSEST 0
#define AGES_MOVE_NAV_PROJECT_TOP     1
/* EOffNavMeshBehavior */
#define AGES_MOVE_OFF_NAV_SWITCH_TO_WALKING 0
#define AGES_MOVE_OFF_NAV_MOVE_WITHOUT_NAV  1
#define AGES_MOVE_OFF_NAV_DO_NOT_MOVE       2
#define AGES_MOVE_OFF_NAV_ROTATE_ONLY       3

typedef struct ages_move_nav_walking_settings {
    uint32_t size; uint32_t version;
    uint32_t sweep_while_nav_walking;      /* true */
    uint32_t project_nav_mesh_walking;     /* false */
    float projection_height_scale_up;      /* 0.67 */
    float projection_height_scale_down;    /* 1.0 */
    float projection_interval;             /* 0.1 s */
    float projection_interp_speed;         /* 12 */
    int32_t project_to_geometry;           /* AGES_MOVE_NAV_PROJECT_TOP */
    int32_t off_nav_mesh;                  /* AGES_MOVE_OFF_NAV_SWITCH_TO_WALKING */
    uint32_t slide_along_nav_mesh_edge;    /* false */
    uint32_t _pad0;
} ages_move_nav_walking_settings;
AGES_ASSERT_SIZE(ages_move_nav_walking_settings, 48);

/* ---- layered moves ---------------------------------------------------------- */
/* EMoveMixMode */
#define AGES_MOVE_MIX_ADDITIVE_VELOCITY       0
#define AGES_MOVE_MIX_OVERRIDE_VELOCITY       1
#define AGES_MOVE_MIX_OVERRIDE_ALL            2
#define AGES_MOVE_MIX_OVERRIDE_ALL_BUT_VERTICAL 3
/* ELayeredMoveFinishVelocityMode */
#define AGES_MOVE_FINISH_MAINTAIN_LAST 0
#define AGES_MOVE_FINISH_SET_VELOCITY  1
#define AGES_MOVE_FINISH_CLAMP_VELOCITY 2

/* Fields every layered move has (FLayeredMoveBase). */
typedef struct ages_move_layered_common {
    float duration;                        /* seconds; < 0 = no time limit (the move ends itself) */
    int32_t mix_mode;                      /* AGES_MOVE_MIX_*, default ADDITIVE_VELOCITY */
    uint32_t priority;                     /* 0..255; higher wins among overrides, then the earlier start */
    int32_t finish_velocity_mode;          /* AGES_MOVE_FINISH_* */
    ages_vec3 finish_set_velocity;         /* SET_VELOCITY */
    float finish_clamp_velocity;           /* CLAMP_VELOCITY */
} ages_move_layered_common;
AGES_ASSERT_SIZE(ages_move_layered_common, 32);

/* ELayeredMove_ConstantVelocitySettingsFlags */
#define AGES_MOVE_VELOCITY_START_RELATIVE  1u
#define AGES_MOVE_VELOCITY_ALWAYS_RELATIVE 2u

typedef struct ages_move_linear_velocity_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    ages_vec3 velocity;
    uint32_t flags;                        /* AGES_MOVE_VELOCITY_* */
    uint32_t magnitude_curve;              /* scales velocity over normalized time */
    uint32_t _pad0;
} ages_move_linear_velocity_params;
AGES_ASSERT_SIZE(ages_move_linear_velocity_params, 64);

typedef struct ages_move_jump_impulse_params {  /* FLayeredMove_JumpImpulseOverDuration */
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    float upwards_speed;
    uint32_t _pad0;
} ages_move_jump_impulse_params;
AGES_ASSERT_SIZE(ages_move_jump_impulse_params, 48);

typedef struct ages_move_jump_to_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    float jump_distance;
    float jump_height;
    uint32_t use_actor_rotation;           /* true: jump along the character's facing */
    uint32_t path_offset_curve;            /* vector curve */
    ages_quat jump_rotation;               /* when use_actor_rotation is false */
    uint32_t time_mapping_curve;
    uint32_t _pad0;
} ages_move_jump_to_params;
AGES_ASSERT_SIZE(ages_move_jump_to_params, 80);

typedef struct ages_move_move_to_params {  /* FLayeredMove_MoveTo and MoveToDynamic */
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    ages_vec3 start_location;
    ages_vec3 target_location;             /* relative to target_body when it is set */
    uint32_t restrict_speed_to_expected;
    uint32_t path_offset_curve;            /* vector curve */
    uint32_t time_mapping_curve;
    uint32_t _pad0;
    uint64_t target_body;                  /* dynamic variant: follow a registered body, 0 = none */
} ages_move_move_to_params;
AGES_ASSERT_SIZE(ages_move_move_to_params, 88);

typedef struct ages_move_radial_impulse_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    ages_vec3 location;                    /* relative to location_body when it is set */
    float radius;
    float magnitude;
    uint32_t is_push;
    uint32_t no_vertical_velocity;
    uint32_t use_fixed_world_direction;
    ages_vec3 fixed_world_direction;       /* unit vector (the original's FRotator as a direction) */
    uint32_t distance_falloff_curve;
    uint32_t magnitude_curve;
    uint32_t _pad0;
    uint64_t location_body;
} ages_move_radial_impulse_params;
AGES_ASSERT_SIZE(ages_move_radial_impulse_params, 104);

typedef struct ages_move_launch_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    ages_vec3 launch_velocity;
    uint32_t force_mode;                   /* mode name id, 0 = none */
} ages_move_launch_params;
AGES_ASSERT_SIZE(ages_move_launch_params, 56);

typedef struct ages_move_multi_jump_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;
    int32_t maximum_in_air_jumps;
    float upwards_speed;
} ages_move_multi_jump_params;
AGES_ASSERT_SIZE(ages_move_multi_jump_params, 48);

/* Root motion from the input's root_motion_* fields, as velocity (the role of
 * FLayeredMove_AnimRootMotion; the animation is sampled by the host). */
typedef struct ages_move_root_motion_params {
    uint32_t size; uint32_t version;
    ages_move_layered_common common;       /* usually OVERRIDE_VELOCITY */
    float scale;                           /* 1 */
    uint32_t _pad0;
} ages_move_root_motion_params;
AGES_ASSERT_SIZE(ages_move_root_motion_params, 48);

/* ---- instant effects -------------------------------------------------------- */
typedef struct ages_move_teleport_params {
    uint32_t size; uint32_t version;
    ages_vec3 target_location;
    uint32_t use_actor_rotation;           /* true: keep the current orientation */
    ages_quat target_rotation;
} ages_move_teleport_params;
AGES_ASSERT_SIZE(ages_move_teleport_params, 40);

typedef struct ages_move_jump_effect_params {  /* FJumpImpulseEffect */
    uint32_t size; uint32_t version;
    float upwards_speed;
    uint32_t _pad0;
} ages_move_jump_effect_params;
AGES_ASSERT_SIZE(ages_move_jump_effect_params, 16);

typedef struct ages_move_apply_velocity_params {
    uint32_t size; uint32_t version;
    ages_vec3 velocity;
    uint32_t additive;                     /* false: replace the velocity */
    uint32_t force_mode;                   /* mode name id, 0 = none */
    uint32_t _pad0;
} ages_move_apply_velocity_params;
AGES_ASSERT_SIZE(ages_move_apply_velocity_params, 32);

/* ---- modifiers -------------------------------------------------------------- */
typedef struct ages_move_stance_params {
    uint32_t size; uint32_t version;
    int32_t stance;                        /* AGES_MOVE_STANCE_CROUCH (prone as 5.9: reserved) */
    uint32_t _pad0;
} ages_move_stance_params;
AGES_ASSERT_SIZE(ages_move_stance_params, 16);

AGES_END_C

#endif /* AGES_EPIC_MOVE_DEFS_H */
