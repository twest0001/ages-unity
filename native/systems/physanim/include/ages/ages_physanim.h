/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_physanim.h - physics-driven animation: ragdolls, controls (active
 * ragdoll), partial-body blends, local-space secondary motion, hit reactions and
 * get-up. Public C API of the "physanim" system library.
 * Design: docs/systems/physanim/DESIGN.md. Our own contract; the library behind
 * it includes code ported from Unreal Engine 5.9 and is covered by the Unreal
 * Engine EULA.
 *
 * physanim simulates nothing itself. It produces and consumes ages_phys structs
 * (ages_phys.h) and the HOST passes them to the phys library (or any solver that
 * can honour them). physanim never calls or links ages_phys.
 *
 * Engine-neutral. Positions and lengths are in the host's space and units
 * (ages_space), mass in kilograms, time in seconds, angles in radians,
 * quaternions (x, y, z, w). Poses follow ages_anim_types.h: one transform per
 * bone, MODEL space = relative to the character's component transform.
 *
 * SIM space is the space the instance's phys bodies live in:
 *   AGES_PHYSANIM_SPACE_WORLD      the world;
 *   AGES_PHYSANIM_SPACE_COMPONENT  the character's component space;
 *   AGES_PHYSANIM_SPACE_BONE       the space of bone `space_bone`.
 * The last two are LOCAL modes: the host gives the instance's bodies a phys world
 * of their own. Instances may share one only if they must not collide with each
 * other: give each a different non-zero collision_group (phys: group g collides
 * only with g and 0).
 *
 * A body's origin and axes are its bone's. Body transform = SIM-space bone
 * transform with scale 1.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system.
 *   READ  concurrent with other READ and RANGE calls.
 *   RANGE job-safe over a disjoint item range; never allocates, never calls back.
 *         An instance appears at most once in the items of one frame call.
 *   ANY   touches no instance: callable from any thread at any time.
 */
#ifndef AGES_PHYSANIM_H
#define AGES_PHYSANIM_H

#include "ages/ages_anim_types.h"
#include "ages/ages_phys.h"

AGES_BEGIN_C

#define AGES_PHYSANIM_SYSTEM_NAME  "physanim"
#define AGES_PHYSANIM_API_MAJOR    1u
#define AGES_PHYSANIM_API_MINOR    0u
#define AGES_PHYSANIM_STATE_SCHEMA 1u

#define AGES_PHYSANIM_CHUNK_INSTANCES AGES_FOURCC('P','A','I','N') /* REQUIRED */
#define AGES_PHYSANIM_ASSET_RAGDOLL   AGES_FOURCC('A','R','A','G')
#define AGES_PHYSANIM_RAGDOLL_BLOB_VERSION 1u

/* Limits (also answered by desc->query). */
#define AGES_PHYSANIM_MAX_INSTANCES 4096u
#define AGES_PHYSANIM_MAX_ASSETS    1024u
#define AGES_PHYSANIM_MAX_BODIES    128u  /* per ragdoll */
#define AGES_PHYSANIM_MAX_SHAPES    256u
#define AGES_PHYSANIM_MAX_JOINTS    128u  /* limit joints */
#define AGES_PHYSANIM_MAX_CONTROLS  512u
#define AGES_PHYSANIM_MAX_SETS      64u   /* control sets, and separately body sets */
#define AGES_PHYSANIM_MAX_PROFILES  64u
#define AGES_PHYSANIM_MAX_PROFILE_UPDATES 4096u
#define AGES_PHYSANIM_COMMANDS_PER_BODY 10u /* layout.command_capacity = body_count * this */

AGES_DEFINE_HANDLE(ages_physanim_instance);

/* ---- control data ----------------------------------------------------------- */

/* ages_physanim_control_data.flags */
#define AGES_PHYSANIM_CONTROL_ENABLED            1u
#define AGES_PHYSANIM_CONTROL_USE_ANIMATION      2u  /* targets follow the input pose; control targets are offsets on top */
#define AGES_PHYSANIM_CONTROL_DISABLE_COLLISION  4u  /* the two controlled bodies do not collide */
#define AGES_PHYSANIM_CONTROL_CHILD_ONLY         8u  /* the parent body is not pushed back */
#define AGES_PHYSANIM_CONTROL_ACCELERATION      16u  /* drives ignore mass (the default) */
#define AGES_PHYSANIM_CONTROL_CUSTOM_POINT      32u  /* use custom_control_point instead of the child's centre of mass */

/* Strength is the drive's frequency in Hz: stiffness = (2 pi strength)^2,
 * damping = extra_damping + 4 pi strength damping_ratio. max_force and
 * max_torque are in phys joint units; 0 = unlimited. */
typedef struct ages_physanim_control_data {
    uint32_t flags;                  /* AGES_PHYSANIM_CONTROL_* */
    float linear_strength;
    float linear_damping_ratio;
    float linear_extra_damping;
    float max_force;
    float angular_strength;
    float angular_damping_ratio;
    float angular_extra_damping;
    float max_torque;
    float linear_target_velocity_multiplier;
    float angular_target_velocity_multiplier;
    ages_vec3 custom_control_point;  /* L, child-body local */
} ages_physanim_control_data;
AGES_ASSERT_SIZE(ages_physanim_control_data, 56);

/* Scales applied on top of the data. Linear values are per axis of the control's
 * parent frame. A max_force / max_torque multiplier <= 0 switches that drive off. */
typedef struct ages_physanim_multiplier {
    ages_vec3 linear_strength;
    ages_vec3 linear_damping_ratio;
    ages_vec3 linear_extra_damping;
    ages_vec3 max_force;
    float angular_strength;
    float angular_damping_ratio;
    float angular_extra_damping;
    float max_torque;
} ages_physanim_multiplier;
AGES_ASSERT_SIZE(ages_physanim_multiplier, 64);

/* ---- body modifiers -------------------------------------------------------- */
#define AGES_PHYSANIM_MOVEMENT_DEFAULT    0 /* leave the body's type as it is */
#define AGES_PHYSANIM_MOVEMENT_KINEMATIC  1
#define AGES_PHYSANIM_MOVEMENT_SIMULATED  2

#define AGES_PHYSANIM_MODIFIER_COLLISION               1u
#define AGES_PHYSANIM_MODIFIER_CCD                     2u
#define AGES_PHYSANIM_MODIFIER_UPDATE_FROM_SIMULATION  4u /* a kinematic body's bone still takes the body transform */

#define AGES_PHYSANIM_TARGET_WORLD                  0
#define AGES_PHYSANIM_TARGET_COMPONENT              1
#define AGES_PHYSANIM_TARGET_OFFSET_IN_BONE         2 /* default */
#define AGES_PHYSANIM_TARGET_OFFSET_IN_WORLD        3
#define AGES_PHYSANIM_TARGET_OFFSET_IN_COMPONENT    4
#define AGES_PHYSANIM_TARGET_IGNORE                 5 /* track the animated bone */

typedef struct ages_physanim_modifier_data {
    int32_t movement;                /* AGES_PHYSANIM_MOVEMENT_* */
    uint32_t flags;                  /* AGES_PHYSANIM_MODIFIER_* */
    float gravity_multiplier;
    float physics_blend_weight;      /* 0 = animation, 1 = simulation */
    int32_t kinematic_target_space;  /* AGES_PHYSANIM_TARGET_* */
} ages_physanim_modifier_data;
AGES_ASSERT_SIZE(ages_physanim_modifier_data, 20);

/* ---- sparse updates (profiles and runtime) ----------------------------------
 * `target` is the name id of a control or body (bodies are named by their bone),
 * or of a set with TARGET_SET; TARGET_ALL ignores it. Only the fields named in
 * field_mask are written. Updates apply in array order. */
#define AGES_PHYSANIM_UPDATE_TARGET_SET 1u
#define AGES_PHYSANIM_UPDATE_TARGET_ALL 2u

/* control field_mask: bit i = the i-th member of ages_physanim_control_data
 * after `flags`; flag bits are set individually through FIELD_FLAG(bit). */
#define AGES_PHYSANIM_FIELD_LINEAR_STRENGTH       (1u << 0)
#define AGES_PHYSANIM_FIELD_LINEAR_DAMPING_RATIO  (1u << 1)
#define AGES_PHYSANIM_FIELD_LINEAR_EXTRA_DAMPING  (1u << 2)
#define AGES_PHYSANIM_FIELD_MAX_FORCE             (1u << 3)
#define AGES_PHYSANIM_FIELD_ANGULAR_STRENGTH      (1u << 4)
#define AGES_PHYSANIM_FIELD_ANGULAR_DAMPING_RATIO (1u << 5)
#define AGES_PHYSANIM_FIELD_ANGULAR_EXTRA_DAMPING (1u << 6)
#define AGES_PHYSANIM_FIELD_MAX_TORQUE            (1u << 7)
#define AGES_PHYSANIM_FIELD_LINEAR_TARGET_VELOCITY  (1u << 8)
#define AGES_PHYSANIM_FIELD_ANGULAR_TARGET_VELOCITY (1u << 9)
#define AGES_PHYSANIM_FIELD_CONTROL_POINT         (1u << 10)
#define AGES_PHYSANIM_FIELD_FLAG(control_flag)    ((uint32_t)(control_flag) << 16)

typedef struct ages_physanim_control_update {
    uint32_t target;
    uint32_t flags;                  /* AGES_PHYSANIM_UPDATE_* */
    uint32_t field_mask;             /* AGES_PHYSANIM_FIELD_* */
    uint32_t _pad0;
    ages_physanim_control_data data;
} ages_physanim_control_update;
AGES_ASSERT_SIZE(ages_physanim_control_update, 72);

typedef struct ages_physanim_multiplier_update {
    uint32_t target;
    uint32_t flags;                  /* AGES_PHYSANIM_UPDATE_* */
    uint32_t _pad0;
    uint32_t _pad1;
    ages_physanim_multiplier multiplier; /* replaces the control's multiplier */
} ages_physanim_multiplier_update;
AGES_ASSERT_SIZE(ages_physanim_multiplier_update, 80);

/* modifier field_mask */
#define AGES_PHYSANIM_MODFIELD_MOVEMENT      (1u << 0)
#define AGES_PHYSANIM_MODFIELD_GRAVITY       (1u << 1)
#define AGES_PHYSANIM_MODFIELD_BLEND_WEIGHT  (1u << 2)
#define AGES_PHYSANIM_MODFIELD_TARGET_SPACE  (1u << 3)
#define AGES_PHYSANIM_MODFIELD_FLAG(modifier_flag) ((uint32_t)(modifier_flag) << 16)

typedef struct ages_physanim_modifier_update {
    uint32_t target;
    uint32_t flags;                  /* AGES_PHYSANIM_UPDATE_* */
    uint32_t field_mask;             /* AGES_PHYSANIM_MODFIELD_* */
    uint32_t _pad0;
    ages_physanim_modifier_data data;
    uint32_t _pad1;
} ages_physanim_modifier_update;
AGES_ASSERT_SIZE(ages_physanim_modifier_update, 40);

/* ---- ragdoll asset (cook input) --------------------------------------------- */

/* Primitive or phys geometry shape in bone space; fields as ages_phys_shape_desc. */
typedef struct ages_physanim_shape_def {
    ages_transform local;
    int32_t geom;                    /* AGES_PHYS_GEOM_SPHERE, BOX, CAPSULE or CONVEX */
    uint32_t flags;                  /* AGES_PHYS_SHAPE_* */
    ages_vec3 p0;
    float radius;
    ages_vec3 p1;
    float margin;
    uint64_t geometry_id;            /* CONVEX: registered in phys by the host */
    uint64_t material_id;            /* registered in phys by the host; 0 = default */
} ages_physanim_shape_def;
AGES_ASSERT_SIZE(ages_physanim_shape_def, 104);

#define AGES_PHYSANIM_BODY_NO_COLLISION 1u
#define AGES_PHYSANIM_BODY_EXPLICIT_COM 2u /* use center_of_mass instead of the shapes' */

typedef struct ages_physanim_body_def {
    int32_t bone;                    /* bone index; bodies are in ascending bone order */
    int32_t movement;                /* default AGES_PHYSANIM_MOVEMENT_KINEMATIC or SIMULATED */
    uint32_t first_shape;
    uint32_t shape_count;            /* >= 1 */
    float mass;                      /* kg; 0 = from the shapes' density */
    float physics_blend_weight;      /* default 1 */
    float gravity_multiplier;        /* default 1 */
    uint32_t flags;                  /* AGES_PHYSANIM_BODY_* */
    float linear_damping;            /* 1/T */
    float angular_damping;           /* 1/T */
    ages_vec3 center_of_mass;        /* L, body-local; BODY_EXPLICIT_COM */
    uint32_t _pad0;
    uint64_t set_mask;               /* bit i = member of body_set_names[i] */
} ages_physanim_body_def;
AGES_ASSERT_SIZE(ages_physanim_body_def, 64);

/* A limit joint between a body and an ancestor body. Frames, motions and limits
 * mean what they mean in ages_phys_joint_desc (twist X, swing1 Z, swing2 Y). */
typedef struct ages_physanim_joint_def {
    int32_t child_body;
    int32_t parent_body;
    ages_transform frame_child;      /* in child-body space */
    ages_transform frame_parent;     /* in parent-body space */
    int32_t linear_motion[3];        /* AGES_PHYS_MOTION_* */
    int32_t angular_motion[3];
    float linear_limit;              /* L */
    ages_vec3 angular_limits;        /* rad: twist, swing1, swing2 */
    uint32_t flags;                  /* AGES_PHYS_JOINT_* (no drive bits) */
    float soft_twist_stiffness;
    float soft_twist_damping;
    float soft_swing_stiffness;
    float soft_swing_damping;
} ages_physanim_joint_def;
AGES_ASSERT_SIZE(ages_physanim_joint_def, 164);

typedef struct ages_physanim_control_def {
    uint32_t name_id;                /* unique within the ragdoll */
    int32_t parent_body;             /* -1 = world-space control */
    int32_t child_body;
    uint32_t _pad0;
    uint64_t set_mask;               /* bit i = member of control_set_names[i] */
    ages_physanim_control_data data;
} ages_physanim_control_def;
AGES_ASSERT_SIZE(ages_physanim_control_def, 80);

typedef struct ages_physanim_profile_def {
    uint32_t name_id;
    uint32_t first_control_update;
    uint32_t control_update_count;
    uint32_t first_modifier_update;
    uint32_t modifier_update_count;
} ages_physanim_profile_def;
AGES_ASSERT_SIZE(ages_physanim_profile_def, 20);

typedef struct ages_physanim_ragdoll_desc {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_RAGDOLL_DESC_VERSION */
    uint64_t skeleton_hash;          /* content_hash of the cooked skeleton, or 0 */
    uint32_t bone_count;             /* 1..AGES_ANIM_MAX_BONES */
    uint32_t body_count;
    uint32_t shape_count;
    uint32_t joint_count;
    uint32_t control_count;
    uint32_t profile_count;
    uint32_t control_update_count;
    uint32_t modifier_update_count;
    uint32_t disabled_pair_count;
    uint32_t control_set_count;
    uint32_t body_set_count;
    uint32_t flags;                  /* reserved, 0 */
    ages_phys_filter filter;         /* applied to every shape */
    const int32_t* parents;          /* [bone_count] */
    const ages_transform* ref_model; /* [bone_count] reference pose, MODEL space */
    const uint32_t* bone_name_ids;   /* [bone_count] */
    const ages_physanim_body_def* bodies;
    const ages_physanim_shape_def* shapes;
    const ages_physanim_joint_def* joints;
    const ages_physanim_control_def* controls;
    const uint32_t* control_set_names;  /* [control_set_count] name ids */
    const uint32_t* body_set_names;     /* [body_set_count] name ids */
    const ages_physanim_profile_def* profiles;
    const ages_physanim_control_update* control_updates;
    const ages_physanim_modifier_update* modifier_updates;
    const uint32_t* disabled_pairs;     /* [2 * disabled_pair_count] body indices */
} ages_physanim_ragdoll_desc;
#define AGES_PHYSANIM_RAGDOLL_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_ragdoll_desc, 192);

/* The caller sets size and version. */
typedef struct ages_physanim_ragdoll_info {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_RAGDOLL_INFO_VERSION */
    uint64_t skeleton_hash;
    uint64_t content_hash;
    uint32_t bone_count;
    uint32_t body_count;
    uint32_t shape_count;
    uint32_t joint_count;
    uint32_t control_count;
    uint32_t profile_count;
    uint32_t control_set_count;
    uint32_t body_set_count;
} ages_physanim_ragdoll_info;
#define AGES_PHYSANIM_RAGDOLL_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_ragdoll_info, 56);

/* ---- instances -------------------------------------------------------------- */
#define AGES_PHYSANIM_SPACE_WORLD     0
#define AGES_PHYSANIM_SPACE_COMPONENT 1
#define AGES_PHYSANIM_SPACE_BONE      2

typedef struct ages_physanim_instance_desc {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_INSTANCE_DESC_VERSION */
    ages_asset_id ragdoll;
    uint64_t user;                   /* copied into every body's and joint's `user` */
    int32_t sim_space;               /* AGES_PHYSANIM_SPACE_* */
    int32_t space_bone;              /* SPACE_BONE only */
    float scale;                     /* > 0: uniform scale of the asset's shapes, joint frames and
                                      * masses. The input pose already includes it. */
    uint32_t flags;                  /* reserved, 0 */
    int32_t collision_group;         /* given to every body (ages_phys_body_desc) */
    uint32_t _pad0;
} ages_physanim_instance_desc;
#define AGES_PHYSANIM_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_instance_desc, 48);

/* Array sizes the host needs. joint_total = limit_joint_count + control_count. */
typedef struct ages_physanim_layout {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_LAYOUT_VERSION */
    uint32_t bone_count;
    uint32_t body_count;
    uint32_t shape_count;
    uint32_t limit_joint_count;
    uint32_t control_count;
    uint32_t joint_total;
    uint32_t disabled_pair_count;
    uint32_t command_capacity;       /* most body commands pre_range can write */
} ages_physanim_layout;
#define AGES_PHYSANIM_LAYOUT_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_layout, 40);

/* Moving-frame settings for LOCAL modes. Defaults (space_settings_set with null):
 * world_alpha 1, velocity_scale_up 1, damping_alpha 1, every max_* 10000 (in
 * metre-based units scaled to host units), every *_alpha 1, externals zero. */
typedef struct ages_physanim_space_settings {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_SPACE_SETTINGS_VERSION */
    float world_alpha;               /* 0 = ignore the character's motion */
    float velocity_scale_up;         /* scales motion along ages_space.up */
    float damping_alpha;             /* how much space motion enters body drag */
    float max_linear_velocity;
    float max_angular_velocity;
    float max_linear_acceleration;
    float max_angular_acceleration;
    float linear_acceleration_alpha;
    float coriolis_alpha;
    float centrifugal_alpha;
    float euler_alpha;
    float angular_acceleration_alpha;
    float linear_velocity_alpha;
    float angular_velocity_alpha;
    ages_vec3 external_linear_velocity;  /* world (wind) */
    ages_vec3 external_angular_velocity;
    ages_vec3 external_linear_drag;      /* 1/T per axis */
} ages_physanim_space_settings;
#define AGES_PHYSANIM_SPACE_SETTINGS_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_space_settings, 100);

#define AGES_PHYSANIM_TARGET_APPLY_CONTROL_POINT 1u

/* Explicit control target, relative to the control's parent (or the world). With
 * CONTROL_USE_ANIMATION it is applied on top of the animation target, in that
 * target's frame, and TARGET_APPLY_CONTROL_POINT has no effect (the animation
 * target already includes the control point). */
typedef struct ages_physanim_control_target {
    uint32_t target;                 /* control or set name id */
    uint32_t flags;                  /* UPDATE_* in bits 0..1; | (TARGET_APPLY_CONTROL_POINT << 8) */
    ages_vec3 position;
    ages_vec3 velocity;              /* L/T */
    ages_vec3 angular_velocity;      /* rad/T */
    ages_quat orientation;
} ages_physanim_control_target;
AGES_ASSERT_SIZE(ages_physanim_control_target, 60);

typedef struct ages_physanim_kinematic_target {
    uint32_t target;                 /* body (bone) name id */
    uint32_t flags;                  /* reserved, 0 */
    ages_transform transform;        /* in the body's kinematic_target_space */
} ages_physanim_kinematic_target;
AGES_ASSERT_SIZE(ages_physanim_kinematic_target, 56);

#define AGES_PHYSANIM_REACT_BELOW 1u /* include every body below `body` */

/* Hit reaction: scale control strength down and blend physics in over `attack`,
 * keep for `hold`, recover over `release`; apply `impulse` at `point` (world) to
 * `body` in the next pre_range. */
typedef struct ages_physanim_react_desc {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_REACT_DESC_VERSION */
    uint32_t body;                   /* body (bone) name id */
    uint32_t flags;                  /* AGES_PHYSANIM_REACT_* */
    float strength_scale;            /* 0..1 at full effect */
    float blend_weight;              /* 0..1 at full effect */
    float attack;
    float hold;
    float release;
    ages_vec3 impulse;               /* M L/T, world */
    ages_vec3 point;                 /* L, world */
} ages_physanim_react_desc;
#define AGES_PHYSANIM_REACT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_react_desc, 60);

/* One joint to rewrite with phys.joint_set (its drive settings changed). */
typedef struct ages_physanim_joint_update {
    ages_phys_joint joint;
    ages_phys_joint_desc desc;
} ages_physanim_joint_update;
AGES_ASSERT_SIZE(ages_physanim_joint_update, 416);

/* ---- frame ------------------------------------------------------------------ */
#define AGES_PHYSANIM_FRAME_TELEPORT 1u /* move bodies with the character; no velocity, no inertia */
#define AGES_PHYSANIM_FRAME_RESET    2u /* snap every body to the input pose with zero velocity */

/* Input and output of pre_range for one instance. The output buffers belong to
 * this item alone. A buffer that is too small makes result
 * AGES_ERR_BUFFER_TOO_SMALL and writes nothing for the item. */
typedef struct ages_physanim_pre_item {
    ages_physanim_instance instance;
    float dt;                        /* seconds of the coming phys step */
    uint32_t flags;                  /* AGES_PHYSANIM_FRAME_* */
    ages_transform component;        /* character transform in the world (scale 1) */
    ages_vec3 gravity;               /* world-space gravity, L/T^2. WORLD mode: the phys world's own
                                      * gravity (used for gravity multipliers). LOCAL modes: the local
                                      * world has ZERO gravity and pre_range adds it. */
    uint32_t _pad0;
    const ages_transform* pose_model;          /* [bone_count] animated pose, MODEL space */
    const ages_phys_body_state* body_states;   /* [body_count] SIM space; null on the first frame */
    ages_phys_body_cmd* out_commands;          /* for phys.bodies_apply */
    ages_phys_joint_target* out_targets;       /* for phys.joints_set_targets */
    ages_physanim_joint_update* out_joint_updates; /* for phys.joint_set, apply before targets */
    uint32_t command_capacity;
    uint32_t target_capacity;
    uint32_t joint_update_capacity;
    uint32_t command_count;          /* out */
    uint32_t target_count;           /* out */
    uint32_t joint_update_count;     /* out */
    int32_t result;                  /* out: ages_result for this item */
    uint32_t _pad1;
} ages_physanim_pre_item;
AGES_ASSERT_SIZE(ages_physanim_pre_item, 152);

typedef struct ages_physanim_post_item {
    ages_physanim_instance instance;
    uint32_t flags;                  /* AGES_PHYSANIM_FRAME_* */
    float alpha;                     /* interpolation from prev_body_states to body_states */
    ages_transform component;
    const ages_transform* pose_model;             /* the same animated pose as pre_range */
    const ages_phys_body_state* body_states;      /* [body_count] after the step */
    const ages_phys_body_state* prev_body_states; /* [body_count] or null (no interpolation) */
    ages_transform* out_pose_model;               /* [bone_count]; may equal pose_model */
    int32_t result;                  /* out */
    uint32_t _pad0;
} ages_physanim_post_item;
AGES_ASSERT_SIZE(ages_physanim_post_item, 104);

/* ---- read-back --------------------------------------------------------------- */
#define AGES_PHYSANIM_FACING_UP   1 /* lying on its back */
#define AGES_PHYSANIM_FACING_DOWN 2 /* lying on its front */
#define AGES_PHYSANIM_FACING_SIDE 3
#define AGES_PHYSANIM_FACING_UPRIGHT 4

/* Get-up helper: how the root body lies, and where to move the character to.
 * `root` is a world transform at the root body's position, rotated about
 * ages_space.up to match the body's head direction. */
typedef struct ages_physanim_recovery {
    uint32_t size; uint32_t version; /* AGES_PHYSANIM_RECOVERY_VERSION */
    int32_t facing;                  /* AGES_PHYSANIM_FACING_* */
    float up_dot;                    /* root forward . up, in the reference pose's frame */
    ages_transform root;
    ages_vec3 root_velocity;
    float max_body_speed;            /* L/T: small = come to rest */
} ages_physanim_recovery;
#define AGES_PHYSANIM_RECOVERY_VERSION 1u
AGES_ASSERT_SIZE(ages_physanim_recovery, 80);

typedef struct ages_physanim_control_state {
    uint32_t name_id;
    int32_t parent_body;
    int32_t child_body;
    uint32_t _pad0;
    ages_physanim_control_data data; /* after profiles and reactions, before multipliers */
    ages_transform target;           /* last drive target, parent frame */
} ages_physanim_control_state;
AGES_ASSERT_SIZE(ages_physanim_control_state, 120);

/* ---- function table ---------------------------------------------------------- */
typedef struct ages_physanim_api {
    uint32_t size; uint32_t version; /* sizeof(ages_physanim_api), AGES_PHYSANIM_API_MINOR */

    /* ANY: validate and write the ragdoll blob through `out`. Deterministic. */
    ages_result (AGES_CALL *ragdoll_cook)(ages_plugin_ctx* ctx, const ages_physanim_ragdoll_desc* desc, const ages_writer* out);

    /* MAIN: flags = AGES_ASSET_REG_*. The blob is untrusted and fully validated.
     * An existing id fails with AGES_ERR_STATE. Assets are not in the state blob:
     * the host re-registers them with the same ids before state_load. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN: AGES_ERR_STATE while an instance uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* READ */
    ages_result (AGES_CALL *ragdoll_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_physanim_ragdoll_info* out_info);

    /* MAIN */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_physanim_instance_desc* desc, ages_physanim_instance* out_instance);
    /* MAIN: the host destroys the phys bodies and joints itself. */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_physanim_instance instance);
    /* READ */
    ages_result (AGES_CALL *instance_layout)(ages_plugin_ctx* ctx, ages_physanim_instance instance, ages_physanim_layout* out_layout);

    /* MAIN: spawn, in this order. Descs point only into the caller's arrays.
     * build_bodies poses the bodies from pose_model; the host calls
     * phys.bodies_create and binds the handles. build_joints writes the limit
     * joints, then one joint per control (created disabled). */
    ages_result (AGES_CALL *instance_build_bodies)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                   const ages_transform* component, const ages_transform* pose_model,
                                                   ages_phys_body_desc* out_bodies, uint32_t body_capacity,
                                                   ages_phys_shape_desc* out_shapes, uint32_t shape_capacity);
    ages_result (AGES_CALL *instance_bind_bodies)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                  const ages_phys_body* bodies, uint32_t count);
    ages_result (AGES_CALL *instance_build_joints)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                   ages_phys_joint_desc* out_joints, uint32_t capacity);
    ages_result (AGES_CALL *instance_bind_joints)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                  const ages_phys_joint* joints, uint32_t count);
    /* MAIN: body pairs for phys.collision_ignore (2 handles per pair); after bind_bodies. */
    ages_result (AGES_CALL *instance_disabled_pairs)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                     ages_phys_body* out_pairs, uint32_t pair_capacity, uint32_t* out_pair_count);
    /* MAIN: forget the bound handles (before respawning or changing world). */
    ages_result (AGES_CALL *instance_unbind)(ages_plugin_ctx* ctx, ages_physanim_instance instance);

    /* MAIN: null restores the defaults. */
    ages_result (AGES_CALL *space_settings_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                const ages_physanim_space_settings* settings);
    /* MAIN: batched changes. Unknown targets are skipped; the first error is returned. */
    ages_result (AGES_CALL *controls_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                          const ages_physanim_control_update* updates, uint32_t count);
    ages_result (AGES_CALL *multipliers_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                             const ages_physanim_multiplier_update* updates, uint32_t count);
    ages_result (AGES_CALL *modifiers_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                           const ages_physanim_modifier_update* updates, uint32_t count);
    ages_result (AGES_CALL *control_targets_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                 const ages_physanim_control_target* targets, uint32_t count);
    ages_result (AGES_CALL *kinematic_targets_set)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                                   const ages_physanim_kinematic_target* targets, uint32_t count);
    /* MAIN: apply a profile's updates in order. name_id 0 restores the asset defaults. */
    ages_result (AGES_CALL *profile_apply)(ages_plugin_ctx* ctx, ages_physanim_instance instance, uint32_t name_id);
    /* MAIN: ramp the physics blend weight of a body, set or all (UPDATE_* flags)
     * to `weight` over `duration` seconds along AGES_EASE_* (LINEAR..QUINTIC_IN_OUT). */
    ages_result (AGES_CALL *blend)(ages_plugin_ctx* ctx, ages_physanim_instance instance, uint32_t target, uint32_t flags,
                                   float weight, float duration, int32_t ease);
    /* MAIN */
    ages_result (AGES_CALL *react)(ages_plugin_ctx* ctx, ages_physanim_instance instance, const ages_physanim_react_desc* desc);

    /* RANGE: items [begin, end). Returns the first item error; every item's
     * `result` is set. */
    ages_result (AGES_CALL *pre_range)(ages_plugin_ctx* ctx, ages_physanim_pre_item* items, uint32_t begin, uint32_t end);
    ages_result (AGES_CALL *post_range)(ages_plugin_ctx* ctx, ages_physanim_post_item* items, uint32_t begin, uint32_t end);

    /* READ: body_states as for post_range, in SIM space. In bone mode the space
     * bone is taken from the reference pose. */
    ages_result (AGES_CALL *instance_recovery)(ages_plugin_ctx* ctx, ages_physanim_instance instance, const ages_transform* component,
                                               const ages_phys_body_state* body_states, uint32_t body_count,
                                               ages_physanim_recovery* out_recovery);
    /* READ: debugger data. AGES_ERR_BUFFER_TOO_SMALL: *out_count = required. */
    ages_result (AGES_CALL *instance_controls)(ages_plugin_ctx* ctx, ages_physanim_instance instance,
                                               ages_physanim_control_state* out_states, uint32_t capacity, uint32_t* out_count);
} ages_physanim_api;

AGES_END_C

#endif /* AGES_PHYSANIM_H */
