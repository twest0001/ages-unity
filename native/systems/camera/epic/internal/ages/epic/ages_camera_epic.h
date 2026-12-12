// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/{Public,Private}/Core/
//             (CameraPose, CameraNodeEvaluator, BlendStackCameraNode, TransientBlendStackCameraNode,
//             PersistentBlendStackCameraNode, DefaultRootCameraNode, CameraRigTransition, CameraEvaluationContextStack),
//           .../Directors/PriorityQueueCameraDirector, .../Math/CriticalDamper, .../ValueInterpolators/*,
//           .../Nodes/{Blends,Common,Input,Collision,Framing,Shakes}/*, .../Services/CameraShakeService;
//           Engine/Plugins/Cameras/EngineCameras/Source/EngineCameras/Private/Shakes/*;
//           Engine/Source/Runtime/Engine/Private/Camera/CameraShakeBase.cpp and CameraShakeSourceComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Internal contract between the ported algorithms (epic/, tracks A and B) and
 * the plugin glue (src/, track C). Not part of the public ABI.
 *
 * Rules for every function here:
 *   - pure over its arguments: no globals, no allocation, no host calls, so
 *     views can be evaluated on any thread;
 *   - maths through ages::dmath (plus exp/pow from src/cam_math.h) for
 *     bit-identical results on every platform; no libm transcendentals;
 *   - every state struct is POD, zero-initialisable (zero = "not started") and
 *     serialised field by field by src/cam_state.cpp.
 */
#ifndef AGES_CAMERA_EPIC_H
#define AGES_CAMERA_EPIC_H

#include "ages/ages_camera.h"

AGES_BEGIN_C

/* ---- data views over a registered set (filled by src/cam_asset.cpp) -------- */

typedef struct ages_camera_epic_set {
    const ages_camera_rig*        rigs;
    const ages_camera_node*       nodes;
    const ages_camera_transition* transitions;
    const ages_camera_shake_desc* shakes;
    const ages_camera_oscillator* oscillators;
    const ages_camera_rule*       rules;
    const uint32_t*               rig_layout_hashes; /* per rig: node types and counts */
    uint32_t rig_count, node_count, transition_count, shake_count, oscillator_count, rule_count;
    uint32_t first_shared_transition, shared_transition_count;
    uint32_t default_rig;
    int32_t  fov_axis;
} ages_camera_epic_set;

typedef struct ages_camera_epic_variable {
    uint32_t id;
    int32_t  type;
    float    value[4];
} ages_camera_epic_variable;

/* The live data of one context, as the stack and director see it. */
typedef struct ages_camera_epic_context {
    ages_camera_context handle;
    uint64_t asset_id;
    ages_transform pivot;
    ages_vec3 velocity;
    int32_t  priority;
    uint64_t order;       /* creation order: newest wins a priority tie */
    uint32_t flags;       /* AGES_CAMERA_CONTEXT_* */
    uint32_t tag_count;
    uint32_t tags[4];
    const ages_camera_target* targets;
    uint32_t target_count;
    uint32_t variable_count;
    const ages_camera_epic_variable* variables;
} ages_camera_epic_context;

/* ---- per-node and per-entry state ------------------------------------------ */

/* Each algorithm documents its own use of these slots. src/cam_state.cpp
 * serialises both arrays as raw 32-bit words (f[] may hold integer bits). */
typedef struct ages_camera_epic_node_state {
    float    f[24];
    uint32_t u[8];
} ages_camera_epic_node_state;
AGES_ASSERT_SIZE(ages_camera_epic_node_state, 128);

#define AGES_CAMERA_EPIC_ENTRY_FROZEN      (1u << 0)
#define AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME (1u << 1)

typedef struct ages_camera_epic_entry {
    uint64_t id;               /* unique per view, never 0 */
    uint64_t asset_id;
    ages_camera_context context;
    uint32_t rig;              /* rig name */
    uint32_t layout_hash;      /* node state is reset when the rig's changes */
    uint32_t flags;            /* AGES_CAMERA_EPIC_ENTRY_* */
    float    age;
    ages_camera_blend blend;
    float    blend_time;
    float    blend_factor;
    float    push_factor;      /* last damped collision push, for debug */
    uint32_t _pad0;
    ages_vec3 control_rotation; /* kept per entry for orientation initialisation */
    uint32_t _pad1;
    ages_camera_pose result;   /* the entry's own pose; reused while frozen */
    ages_camera_epic_node_state nodes[AGES_CAMERA_MAX_NODES];
} ages_camera_epic_entry;

/* entries[0] is the oldest. */
typedef struct ages_camera_epic_stack {
    uint32_t count;
    uint32_t layer;              /* AGES_CAMERA_LAYER_*, set by src/ */
    uint64_t next_id;
    ages_camera_epic_entry entries[AGES_CAMERA_MAX_STACK];
} ages_camera_epic_stack;

/* How the stack reaches data it does not own. Both may return null (the set was
 * unregistered, or the context destroyed): such an entry keeps its last pose. */
typedef struct ages_camera_epic_env {
    void* user;
    const ages_camera_epic_set* (*find_set)(void* user, uint64_t asset_id);
    const ages_camera_epic_context* (*find_context)(void* user, ages_camera_context context);
    const ages_space* space;
} ages_camera_epic_env;

/* ---- frame parameters ------------------------------------------------------ */

/* Queries one view wants this frame, and the answers it has. A query id is
 * (view slot << 48) | (layer << 40) | (entry id << 8) | node index; the epic
 * code fills everything but the view slot, which src/ adds. */
typedef struct ages_camera_epic_queries {
    uint32_t count;                 /* wanted */
    uint32_t answer_count;
    ages_camera_query wanted[AGES_CAMERA_MAX_QUERIES];
    ages_camera_query_result answers[AGES_CAMERA_MAX_QUERIES];
} ages_camera_epic_queries;

#define AGES_CAMERA_EPIC_FIRST_FRAME (1u << 0)
#define AGES_CAMERA_EPIC_CUT         (1u << 1)

typedef struct ages_camera_epic_node_context {
    const ages_space* space;
    const ages_camera_epic_context* context;
    const ages_camera_epic_set* set; /* the rig's set (shake nodes look up shakes) */
    float    dt;
    float    aspect;
    uint32_t flags;              /* AGES_CAMERA_EPIC_FIRST_FRAME | CUT */
    int32_t  fov_axis;
    ages_vec3* control_rotation; /* in/out, {yaw, pitch, roll}; main layer: the entry's own */
    const ages_camera_epic_variable* view_variables; /* the context's own override these */
    uint32_t view_variable_count;
    ages_vec3 joint_pivot;       /* the last boom arm pivot */
    uint32_t has_joint;
    uint32_t rng_seed;
} ages_camera_epic_node_context;

/* ---- pose and rotation (cam_pose.cpp, track A) ----------------------------- */
ages_quat ages_camera_epic_quat_from_rotation(const ages_space* space, ages_vec3 yaw_pitch_roll);
ages_vec3 ages_camera_epic_rotation_from_quat(const ages_space* space, ages_quat q);
/* Vector given as {right, up, forward} of `frame` -> host space. */
ages_vec3 ages_camera_epic_to_host(const ages_space* space, ages_quat frame, ages_vec3 right_up_forward);
void ages_camera_epic_pose_default(const ages_space* space, ages_camera_pose* out);
/* from = lerp(from, to, t). Location and lens fields linearly, rotation by
 * yaw/pitch/roll along the shortest arc, focal length against FOV as UE. */
void ages_camera_epic_pose_lerp(const ages_space* space, ages_camera_pose* from, const ages_camera_pose* to, float t,
                                float aspect);

/* ---- interpolation (cam_interp.cpp, track A) ------------------------------- */
typedef struct ages_camera_epic_interp {
    int32_t type;                /* AGES_CAMERA_INTERP_* */
    float a, b, c;
    float current, target, velocity, intermediate;
} ages_camera_epic_interp;
AGES_ASSERT_SIZE(ages_camera_epic_interp, 32);
void ages_camera_epic_interp_init(ages_camera_epic_interp* s, int32_t type, float a, float b, float c);
void ages_camera_epic_interp_reset(ages_camera_epic_interp* s, float current, float target);
float ages_camera_epic_interp_run(ages_camera_epic_interp* s, float dt, uint32_t cut);
/* FCriticalDamper: x converges to 0 while its base moves by forced_movement. */
void ages_camera_epic_critical_damper(float w0, float* x0, float* v0, float forced_movement, float dt);

/* ---- blends (cam_blend.cpp, track A) --------------------------------------- */
float ages_camera_epic_easing(int32_t easing, float t);
/* Advance by dt and return the factor; *out_finished is 1 once time >= duration. */
float ages_camera_epic_blend_step(const ages_camera_blend* blend, float* time, float dt, uint32_t* out_finished);
/* into = blend(into, entry_pose) by the entry's blend (all types); `time` is the
 * entry's blend time after blend_step. */
void ages_camera_epic_blend_apply(const ages_space* space, const ages_camera_blend* blend, float factor, float time, float aspect,
                                  const ages_camera_epic_context* context, ages_camera_pose* into,
                                  const ages_camera_pose* entry_pose);

/* ---- nodes (cam_nodes.cpp, cam_input.cpp, track A) ------------------------- */
/* Runs every node type except COLLISION_PUSH (the stack handles it with the two
 * functions below); framing and shake nodes forward to track B's functions. */
void ages_camera_epic_run_node(const ages_camera_node* node, ages_camera_epic_node_context* nc,
                               ages_camera_epic_node_state* state, ages_camera_pose* pose);

/* NODE_INPUT_ROTATE (cam_input.cpp). */
void ages_camera_epic_input_rotate(const ages_camera_node* node, ages_camera_epic_node_context* nc);
/* Copy `node` with its bound variables written into p[] (cam_nodes.cpp). */
void ages_camera_epic_bind_node(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                ages_camera_node* out);
const ages_camera_epic_variable* ages_camera_epic_find_variable(const ages_camera_epic_context* context,
                                                                const ages_camera_epic_variable* view_variables,
                                                                uint32_t view_variable_count, uint32_t id);

/* ---- collision (cam_collision.cpp, track B) -------------------------------- */
/* Fill start (safe position), end (the pose position), radius and mask of the
 * sweep this node needs; returns 0 if collision is off or there is no safe
 * position. id, view, context and flags are the caller's. */
uint32_t ages_camera_epic_collision_query(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                          const ages_camera_pose* pose, ages_camera_query* out);
/* push = 1 - hit fraction (0 when found_hit is 0). Damps it, moves the pose
 * toward safe_position and returns the damped factor. */
float ages_camera_epic_collision_apply(const ages_camera_node* node, const ages_camera_epic_node_context* nc,
                                       ages_camera_epic_node_state* state, uint32_t found_hit, float push,
                                       ages_vec3 safe_position, ages_camera_pose* pose);

/* ---- framing (cam_framing.cpp, track B) ------------------------------------ */
void ages_camera_epic_run_framing(const ages_camera_node* node, ages_camera_epic_node_context* nc,
                                  ages_camera_epic_node_state* state, ages_camera_pose* pose);
void ages_camera_epic_framing_debug(const ages_camera_node* node, const ages_camera_epic_node_state* state,
                                    ages_camera_debug_framing* out);

/* ---- shakes (cam_shake.cpp, track B) --------------------------------------- */
typedef struct ages_camera_epic_shake {
    uint64_t id;                 /* the public handle */
    uint64_t asset_id;
    uint32_t shake;              /* name */
    float    scale;
    int32_t  play_space;
    uint32_t flags;              /* playing, blending in, blending out */
    ages_vec3 user_rotation;
    float    duration;           /* <= 0 = until stopped */
    float    elapsed, blend_in_time, blend_out_time;
    float    offsets[AGES_CAMERA_MAX_OSCILLATORS];
    uint32_t _pad0;
} ages_camera_epic_shake;

typedef struct ages_camera_epic_shake_delta {
    float channel[AGES_CAMERA_CHANNEL_COUNT]; /* already scaled by the blend weight */
} ages_camera_epic_shake_delta;

/* Keeps id, asset_id, shake, scale, play_space, user_rotation; sets the rest. */
void ages_camera_epic_shake_start(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc,
                                  const ages_camera_oscillator* oscillators, float duration_override, uint32_t seed);
void ages_camera_epic_shake_stop(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc, uint32_t immediately);
/* Returns 0 when the shake has ended. */
uint32_t ages_camera_epic_shake_update(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc,
                                       const ages_camera_oscillator* oscillators, float dt,
                                       ages_camera_epic_shake_delta* out);
/* Apply in the play space with `scale` (shake scale times source attenuation),
 * keeping pitch within +/- 89.9 degrees. */
void ages_camera_epic_shake_apply(const ages_space* space, const ages_camera_epic_shake_delta* delta, float scale,
                                  int32_t play_space, ages_vec3 user_rotation, ages_camera_pose* pose);
float ages_camera_epic_attenuation(float distance, float inner_radius, float outer_radius, int32_t attenuation);
float ages_camera_epic_perlin1(float x);
/* A SHAKE node: a continuous shake of nc->set's desc named i[0], scaled by p[0]. */
void ages_camera_epic_run_shake_node(const ages_camera_node* node, ages_camera_epic_node_context* nc,
                                     ages_camera_epic_node_state* state, ages_camera_pose* pose);

/* ---- transitions, stack, director (cam_transition/stack/system.cpp, A) ----- */
/* Null if the set has no rig of that name. */
const ages_camera_rig* ages_camera_epic_find_rig(const ages_camera_epic_set* set, uint32_t name);
/* Searched: the old rig's exit transitions, its set's shared ones, the new
 * rig's enter transitions, its set's shared ones.
 * Null = no match (POP). from_* may be null (nothing to blend from). */
const ages_camera_transition* ages_camera_epic_find_transition(const ages_camera_epic_set* from_set,
                                                               const ages_camera_rig* from_rig,
                                                               const ages_camera_epic_set* to_set,
                                                               const ages_camera_rig* to_rig);
/* The rig the director wants for this context (rig name, 0 = none). */
uint32_t ages_camera_epic_director_select(const ages_camera_epic_set* set, const ages_camera_epic_context* context,
                                          const ages_camera_epic_variable* view_variables, uint32_t view_variable_count);
/* Index of the winning context, or -1. */
int32_t ages_camera_epic_pick_context(const ages_camera_epic_context* contexts, uint32_t count);

/* Push `rig` for `context` if it differs from the top entry (or force), with the
 * matching transition and orientation initialisation. Returns the entry id, 0
 * if nothing was pushed. */
uint64_t ages_camera_epic_stack_push(ages_camera_epic_stack* stack, const ages_camera_epic_env* env, uint64_t asset_id,
                                     ages_camera_context context, uint32_t rig, uint32_t force,
                                     ages_vec3* view_control_rotation);

/* Everything a stack run needs about the view. */
typedef struct ages_camera_epic_run {
    float    dt;
    float    aspect;
    uint32_t flags;              /* AGES_CAMERA_EPIC_CUT */
    uint32_t rng_seed;
    const ages_camera_epic_variable* view_variables;
    uint32_t view_variable_count;
    ages_vec3* control_rotation;
    ages_camera_epic_queries* queries;
} ages_camera_epic_run;

/* Main layer: run every entry, blend oldest to newest, pop below a full one. */
void ages_camera_epic_stack_run_transient(ages_camera_epic_stack* stack, const ages_camera_epic_env* env,
                                          const ages_camera_epic_run* run, ages_camera_pose* pose);
/* Base, global, visual: run each entry in turn on the same pose. With
 * stop_at_same_frame != 0, stop at the first same-frame collision node and
 * return ((entry index << 16 | node index) + 1) to resume from; else return
 * UINT32_MAX. `from` is a previous return value, or 0 to start. */
uint32_t ages_camera_epic_stack_run_persistent(ages_camera_epic_stack* stack, const ages_camera_epic_env* env,
                                               const ages_camera_epic_run* run, ages_camera_pose* pose,
                                               uint32_t from, uint32_t stop_at_same_frame);

AGES_END_C

#endif /* AGES_CAMERA_EPIC_H */
