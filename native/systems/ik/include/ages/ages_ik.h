/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_ik.h - ages_ik: character IK on plain pose arrays.
 *
 * Own contract (docs/systems/ik/DESIGN.md). Append-only within API major 1. This
 * header is our own code. What sits behind it:
 *   - two-bone limb IK with a pole target, stretch limits and soft IK: the 5.9
 *     TwoBoneIK and SoftIK solvers (native/epic/anim/two_bone_ik.hpp and
 *     native/systems/ik/epic/soft_ik.hpp, EULA only);
 *   - hand IK on a moving target with a finger-grip solver (fingers curl to a
 *     cylinder or rim, thumb opposed), foot placement on uneven ground, a look-at
 *     (aim) solver and a light position-based full-body solver: AGES code in src/.
 * Asset-driven rigs and the 5.9 full-body solver stay in ages_retarget; both
 * libraries work on the same ages_transform pose arrays, so one character can
 * use either.
 *
 * Model: a CHARACTER is a skeleton (parent array plus a reference pose, MODEL
 * space) with LIMBS (root, mid, end bone), HANDS (an arm limb plus fingers), FEET
 * (a leg limb), AIMS (a bone chain that turns an axis at a target) and an optional
 * full-body bone set. Every frame the host passes the animated pose in MODEL space
 * (relative to the character root, in the host's axes and units), a list of GOALS
 * and gets the solved pose back in the same array. Goals are in MODEL space.
 *
 * Solve order inside one character, fixed: foot placement (pelvis and legs), the
 * full-body solver, limb goals, hand grips, aims. Calls marked MAIN, READ and
 * RANGE follow docs/ARCHITECTURE.md section 4. Every ages_ikx_* name keeps this
 * prefix so the header can sit beside ages_retarget.h.
 */
#ifndef AGES_IK_H
#define AGES_IK_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_IK_SYSTEM_NAME  "ik"
#define AGES_IK_API_MAJOR    1u
#define AGES_IK_API_MINOR    0u
#define AGES_IK_STATE_SCHEMA 2u

#define AGES_IK_CHUNK_CHARACTERS AGES_FOURCC('I','K','C','H') /* REQUIRED */

#define AGES_IKX_MAX_BONES      256u
#define AGES_IKX_MAX_LIMBS      8u
#define AGES_IKX_MAX_HANDS      4u
#define AGES_IKX_MAX_FEET       4u
#define AGES_IKX_MAX_AIMS       4u
#define AGES_IKX_AIM_BONES      4u
#define AGES_IKX_MAX_FBIK_BONES 64u
#define AGES_IKX_FINGERS        5u   /* finger 0 is the thumb */
#define AGES_IKX_PHALANGES      3u   /* bones per finger; -1 = absent */

AGES_DEFINE_HANDLE(ages_ikx_character);

/* ======================================================================== *
 *  Character
 * ======================================================================== */
#define AGES_IKX_LIMB_LEG 1u  /* default bend hint faces forward (knee) instead of back (elbow) */

typedef struct ages_ikx_limb_desc {
    int32_t  root; int32_t mid; int32_t end;  /* bone indices; root < mid < end, each the parent of the next */
    uint32_t flags;                           /* AGES_IKX_LIMB_* */
    ages_vec3 bend_hint;                      /* MODEL direction the joint bends toward in the reference pose; zero = by flags */
    float    _pad0;
} ages_ikx_limb_desc;
AGES_ASSERT_SIZE(ages_ikx_limb_desc, 32);

typedef struct ages_ikx_hand_desc {
    int32_t  limb;                            /* the arm limb; its end bone is the hand */
    uint32_t _pad0;
    int32_t  fingers[15];                     /* [finger * 3 + phalanx] bone index or -1; finger 0 = thumb, then index to little */
    ages_vec3 palm_normal;                    /* reference pose, MODEL: points out of the palm */
    float    _pad1;
} ages_ikx_hand_desc;
AGES_ASSERT_SIZE(ages_ikx_hand_desc, 84);

typedef struct ages_ikx_foot_desc {
    int32_t  limb;                            /* the leg limb; its end bone is the ankle */
    int32_t  toe_bone;                        /* -1 = none */
    float    ankle_height;                    /* ankle above the sole; 0 = the reference pose's height above the ground plane */
    float    _pad0;
} ages_ikx_foot_desc;
AGES_ASSERT_SIZE(ages_ikx_foot_desc, 16);

typedef struct ages_ikx_aim_desc {
    int32_t  bones[4];                        /* base to tip; -1 ends the list; the tip carries the aim axis */
    float    weights[4];                     /* share of the turn per bone (normalised) */
    ages_vec3 axis;                           /* the tip bone's own axis that points at the target */
    float    max_angle;                       /* radians; total turn limit, 0 = none */
} ages_ikx_aim_desc;
AGES_ASSERT_SIZE(ages_ikx_aim_desc, 48);

/* Runtime tuning of one character. Defaults (ages_ikx_params_default) are in the host's units. */
typedef struct ages_ikx_params {
    uint32_t size; uint32_t version;          /* AGES_IKX_PARAMS_VERSION */
    float    plant_height;                    /* sole height at which a foot counts as planted */
    float    lift_height;                     /* sole height at which a foot is fully free of the ground */
    float    pelvis_halflife;                 /* seconds; 0 = no smoothing */
    float    foot_halflife;
    float    max_pelvis_drop;                 /* host units */
    float    max_pelvis_raise;
    float    max_foot_tilt;                   /* radians */
    float    curl_halflife;                   /* finger curl smoothing; 0 = none */
    int32_t  fbik_iterations;
    float    fbik_pose_stiffness;             /* 0..1 per iteration: pull toward the animated pose */
    float    fbik_root_stiffness;             /* 0..1: how firmly the root bone stays where it was animated */
    int32_t  fbik_pin_iterations;             /* extra iterations with the effector bones pinned on their targets */
} ages_ikx_params;
#define AGES_IKX_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_ikx_params, 56);

typedef struct ages_ikx_character_desc {
    uint32_t size; uint32_t version;          /* AGES_IKX_CHARACTER_DESC_VERSION */
    uint32_t bone_count;                      /* 2..AGES_IKX_MAX_BONES */
    uint32_t limb_count;
    uint32_t hand_count;
    uint32_t foot_count;
    uint32_t aim_count;
    uint32_t fbik_bone_count;                 /* 0 = no full-body solver */
    const int32_t* parents;                   /* [bone_count]; parents[i] < i; -1 = root */
    const ages_transform* ref_pose;           /* [bone_count]; reference pose, MODEL space, feet on the ground plane */
    int32_t  pelvis_bone;                     /* moved by foot placement; -1 = none */
    uint32_t _pad0;
    ages_ikx_limb_desc limbs[8];
    ages_ikx_hand_desc hands[4];
    ages_ikx_foot_desc feet[4];
    ages_ikx_aim_desc  aims[4];
    int32_t  fbik_bones[64];                  /* the bones the full-body solver moves; parents of members must be members or outside */
    uint64_t user_data;
} ages_ikx_character_desc;
#define AGES_IKX_CHARACTER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_ikx_character_desc, 1168);

/* ======================================================================== *
 *  Goals and frames
 * ======================================================================== */
#define AGES_IKX_GOAL_LIMB 1  /* index = limb: reach `position` (and `rotation` with AGES_IKX_GF_ROTATION) */
#define AGES_IKX_GOAL_GRIP 2  /* index = hand: palm on a cylinder; position = the grasp centre on its axis, then axis, radius */
#define AGES_IKX_GOAL_FOOT 3  /* index = foot: ground hit `position` and normal `axis`; AGES_IKX_GF_GROUND when valid */
#define AGES_IKX_GOAL_AIM  4  /* index = aim: look at `position` */
#define AGES_IKX_GOAL_FBIK 5  /* index = bone: full-body effector at `position` (and `rotation` with ROTATION) */

#define AGES_IKX_GF_ROTATION 1u   /* use rotation / rotation_weight */
#define AGES_IKX_GF_POLE     2u   /* use pole as the joint target; otherwise the animated joint, else the bend hint */
#define AGES_IKX_GF_GROUND   4u   /* FOOT: the ground hit is valid */
#define AGES_IKX_GF_STRETCH  8u   /* LIMB, GRIP: allow stretching to max_stretch */
#define AGES_IKX_GF_LEFT     16u  /* GRIP: the thumb points along -axis (default +axis), so the hand wraps the other way */
#define AGES_IKX_GF_OWN_ROLL 32u  /* GRIP: the caller owns the hand's roll: the hand takes `rotation` (model space) and the arm reaches the contact for it */
#define AGES_IKX_GF_FLIP_WRAP 64u /* GRIP: the fingers wrap the other way round the cylinder (the thumb side is swapped) */

typedef struct ages_ikx_goal {
    uint32_t kind;                /* AGES_IKX_GOAL_* */
    uint32_t index;
    uint32_t flags;               /* AGES_IKX_GF_* */
    float    weight;              /* 0..1 blend of the whole goal */
    ages_vec3 position;
    float    rotation_weight;     /* 0..1 */
    ages_quat rotation;
    ages_vec3 pole;
    float    soft_percent;        /* LIMB: 1 or 0 = no soft IK; 0.9 = soften the last 10 percent of reach */
    ages_vec3 axis;               /* GRIP: cylinder axis (unit); FOOT: ground normal (unit) */
    float    radius;              /* GRIP: cylinder radius */
    ages_vec3 contact;            /* GRIP: direction from the axis to the contact point (unit, not along axis); zero = nearest to the palm */
    float    curl;                /* GRIP: finger curl weight 0..1 */
    float    max_stretch;         /* 1 = none; UE MaxStretchScale */
    float    stretch_start;       /* reach ratio where stretching starts; UE StartStretchRatio */
    float    thumb_opposition;    /* GRIP: radians of thumb opposition */
    float    pad_distance;        /* GRIP: distance from fingertip pads to the surface; default 0 */
} ages_ikx_goal;
AGES_ASSERT_SIZE(ages_ikx_goal, 112);

/* Optional per-goal output, same order as the goals. */
typedef struct ages_ikx_result {
    float    error;               /* LIMB: end bone to target; GRIP: palm to the surface; FOOT: sole to ground; AIM: angle; FBIK: bone to target */
    float    stretch;             /* LIMB, GRIP: scale used on the limb (1 = none) */
    float    aux;                 /* GRIP: mean fingertip gap to the surface; FOOT: pelvis offset; LIMB: reach ratio */
    uint32_t flags;               /* bit 0: target out of reach */
} ages_ikx_result;
AGES_ASSERT_SIZE(ages_ikx_result, 16);

typedef struct ages_ikx_frame {
    uint32_t size; uint32_t version;          /* AGES_IKX_FRAME_VERSION */
    uint32_t flags; float delta_time;         /* seconds; 0 = no smoothing this frame */
    const ages_ikx_character* characters;     /* [count] */
    uint64_t count;
    ages_transform* poses;                    /* read, then overwritten; MODEL space */
    const uint32_t* pose_offsets;             /* [count] first bone of each character's pose in poses */
    const ages_ikx_goal* goals;               /* concatenated per character */
    const uint32_t* goal_offsets;             /* [count] */
    const uint32_t* goal_counts;              /* [count] */
    ages_ikx_result* results;                 /* parallel to goals, or null */
} ages_ikx_frame;
#define AGES_IKX_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_ikx_frame, 80);

/* ======================================================================== *
 *  The function table
 * ======================================================================== */
typedef struct ages_ik_api {
    uint32_t size; uint32_t version;     /* version = AGES_IK_API_MINOR */

    /* MAIN. Fills the 5.9-derived defaults in the host's units. */
    ages_result (AGES_CALL *params_default)(ages_plugin_ctx* ctx, ages_ikx_params* out);
    ages_result (AGES_CALL *character_create)(ages_plugin_ctx* ctx, const ages_ikx_character_desc* desc,
                                              ages_ikx_character* out);                          /* MAIN */
    ages_result (AGES_CALL *character_destroy)(ages_plugin_ctx* ctx, ages_ikx_character h);       /* MAIN */
    ages_result (AGES_CALL *character_set_params)(ages_plugin_ctx* ctx, ages_ikx_character h,
                                                  const ages_ikx_params* params);                /* MAIN */
    /* MAIN. Forget smoothing history (a teleport, a respawn). */
    ages_result (AGES_CALL *character_reset)(ages_plugin_ctx* ctx, ages_ikx_character h);
    /* READ. Limb lengths from the reference pose: upper, lower. */
    ages_result (AGES_CALL *limb_lengths)(ages_plugin_ctx* ctx, ages_ikx_character h, uint32_t limb,
                                          float* out_upper, float* out_lower);
    /* RANGE. Items [begin, end) of the frame. Characters are independent. */
    void (AGES_CALL *solve_range)(ages_plugin_ctx* ctx, const ages_ikx_frame* frame,
                                  uint32_t begin, uint32_t end, uint32_t worker_index);
} ages_ik_api;
AGES_ASSERT_SIZE(ages_ik_api, 8 + 8 * 7);

AGES_END_C

#endif /* AGES_IK_H */
