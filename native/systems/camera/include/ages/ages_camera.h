/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_camera.h - gameplay cameras: camera rigs made of nodes, a blend stack
 * with transitions, a director, framing, collision push, dampers and camera
 * shakes. Public C API of the "camera" system library
 * (docs/systems/camera/DESIGN.md).
 *
 * The library decides where each camera is. The engine supplies targets, input
 * and sphere casts, and applies the resulting pose to its own camera.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions, directions and distances are in the host's space
 *     (ages_host_api.space) and host units. Nothing assumes an engine's axes.
 *   - Lens values carry their unit in the field name (_mm) or are the usual
 *     photographic ones (f-stop, 1/s, ISO).
 *   - Angles are radians. A "rotation" given as ages_vec3 is {yaw, pitch, roll}:
 *       yaw   about space->up; positive turns forward toward right;
 *       pitch about the yawed right axis; positive looks up;
 *       roll  about the yawed and pitched forward axis; positive drops the right side.
 *   - Fields of view in poses are vertical, whatever axis the asset used.
 *   - "name" values are ages_name_id() of the authored string. 0 means none/any.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN   never concurrent with any other call into this system;
 *   RANGE  job-safe over a disjoint range of the views passed to frame_begin;
 *   READ   concurrent with other READ and RANGE calls (not during RANGE for the
 *          views a RANGE call is writing);
 *   ANY    pure function of its arguments.
 *
 * Frame order (DESIGN 5.1), repeated every frame:
 *   queries_submit (previous frame), contexts_update, variables_write,
 *   sources_update, frame_begin, evaluate_range..., queries_read(SAME_FRAME) +
 *   queries_submit, resolve_range..., frame_end, queries_read(NEXT_FRAME).
 * resolve_range must cover every view even when there are no same-frame queries.
 * A frame call out of order returns AGES_CAMERA_ERR_FRAME_ORDER.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_CAMERA_H
#define AGES_CAMERA_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_CAMERA_API_MAJOR 1u
#define AGES_CAMERA_API_MINOR 0u
#define AGES_CAMERA_STATE_SCHEMA 1u

#define AGES_CAMERA_ERR_FRAME_ORDER (-100)

/* Limits (also answered by desc->query with the lower-case names, e.g. "max_views"). */
#define AGES_CAMERA_MAX_VIEWS 64u
#define AGES_CAMERA_MAX_CONTEXTS 16u    /* per view */
#define AGES_CAMERA_MAX_STACK 8u        /* entries per layer; the oldest is dropped */
#define AGES_CAMERA_MAX_SHAKES 32u      /* running per view */
#define AGES_CAMERA_MAX_SOURCES 256u
#define AGES_CAMERA_MAX_RIGS 256u       /* per set */
#define AGES_CAMERA_MAX_NODES 32u       /* per rig */
#define AGES_CAMERA_MAX_TRANSITIONS 1024u /* per set */
#define AGES_CAMERA_MAX_QUERIES 16u     /* per view and frame */
#define AGES_CAMERA_MAX_EVENTS 16u      /* per view and frame */
#define AGES_CAMERA_MAX_TARGETS 8u      /* per context */
#define AGES_CAMERA_MAX_VARIABLES 64u   /* per view, and per context */
#define AGES_CAMERA_MAX_TAGS 4u         /* per rig and per context */
#define AGES_CAMERA_MAX_OSCILLATORS 16u /* per shake */

AGES_DEFINE_HANDLE(ages_camera_view);
AGES_DEFINE_HANDLE(ages_camera_context);
AGES_DEFINE_HANDLE(ages_camera_shake);
AGES_DEFINE_HANDLE(ages_camera_source);

/* ---- enumerations ---------------------------------------------------------- */

/* Rig layers, evaluated in this order. */
#define AGES_CAMERA_LAYER_BASE   0  /* persistent; runs first on the pose */
#define AGES_CAMERA_LAYER_MAIN   1  /* blend stack: the gameplay rig and its transitions */
#define AGES_CAMERA_LAYER_GLOBAL 2  /* persistent; runs on the blended pose */
#define AGES_CAMERA_LAYER_VISUAL 3  /* persistent; shakes and other visual-only offsets */

#define AGES_CAMERA_VAR_FLOAT    0
#define AGES_CAMERA_VAR_BOOL     1
#define AGES_CAMERA_VAR_VEC2     2
#define AGES_CAMERA_VAR_VEC3     3
#define AGES_CAMERA_VAR_ROTATION 4  /* {yaw, pitch, roll} */

/* Built-in variables (name strings; ids are ages_name_id of these). */
#define AGES_CAMERA_VARNAME_CONTROL_ROTATION "ages.control_rotation" /* rotation, per view */
#define AGES_CAMERA_VARNAME_LOOK_INPUT       "ages.look_input"       /* vec2, host-written, x = yaw, y = pitch, in [-1,1] */
#define AGES_CAMERA_VARNAME_MOVE_INPUT       "ages.move_input"       /* vec2, host-written */

/* Offset spaces. */
#define AGES_CAMERA_SPACE_CAMERA  0  /* the pose so far: x right, y up, z forward */
#define AGES_CAMERA_SPACE_PIVOT   1  /* the context pivot's rotation */
#define AGES_CAMERA_SPACE_CONTROL 2  /* the control rotation */
#define AGES_CAMERA_SPACE_WORLD   3  /* host axes: x = space->right, y = space->up, z = space->forward */
/* Every authored offset triple in this header is {right, up, forward} in its space. */

/* Value interpolators (boom arm, collision push, auto rotate). */
#define AGES_CAMERA_INTERP_NONE            0
#define AGES_CAMERA_INTERP_CRITICAL_DAMPER 1  /* a = natural frequency w0 */
#define AGES_CAMERA_INTERP_IIR             2  /* a = speed */
#define AGES_CAMERA_INTERP_DOUBLE_IIR      3  /* a = primary speed, b = intermediate speed */
#define AGES_CAMERA_INTERP_ACCEL_DECEL     4  /* a = acceleration, b = deceleration, c = max speed */

/* ---- nodes ----------------------------------------------------------------- */
/* A rig is a list of nodes run in order on the camera pose. Each node uses i[]
 * and p[] as listed. Offsets are {right, up, forward}; rotations {yaw, pitch, roll}. */

#define AGES_CAMERA_NODE_OFFSET           1  /* p0-2 offset, p3-5 rotation; i0 space */
#define AGES_CAMERA_NODE_SET_LOCATION     2  /* p0-2 location; i0 space */
#define AGES_CAMERA_NODE_SET_ROTATION     3  /* p0-2 rotation; i0 space */
#define AGES_CAMERA_NODE_ATTACH           4  /* flags ATTACH_*; p0-2 pivot-space offset */
#define AGES_CAMERA_NODE_BOOM_ARM         5  /* p0-2 boom offset; p3 max forward factor, p4 max backward factor;
                                              * p5-7 interpolator a,b,c; i0 interpolator type; flags BOOM_* */
#define AGES_CAMERA_NODE_INPUT_ROTATE     6  /* accumulate a vec2 variable into the control rotation:
                                              * p0 yaw rad/s, p1 pitch rad/s, p2 pitch min, p3 pitch max,
                                              * p4 yaw min, p5 yaw max (min == max: unlimited);
                                              * i0 variable name (0 = ages.look_input); flags INPUT_* */
#define AGES_CAMERA_NODE_AUTO_ROTATE      7  /* p0 wait s, p1 deactivation threshold rad, p2-4 interpolator a,b,c;
                                              * i0 interpolator type, i1 AUTO_ROTATE_* direction; flags bit0 yaw, bit1 pitch */
#define AGES_CAMERA_NODE_DAMPEN_POSITION  8  /* p0 forward, p1 lateral, p2 vertical damping factor (0 = off); i0 space */
#define AGES_CAMERA_NODE_DAMPEN_ROTATION  9  /* p0 yaw, p1 pitch, p2 roll damping factor (0 = off) */
#define AGES_CAMERA_NODE_LENS            10  /* flags LENS_* say which of these to set: p0 fov rad (set's fov_axis),
                                              * p1 focal length mm, p2 aperture, p3 focus distance, p4 sensor width mm,
                                              * p5 sensor height mm, p6 near, p7 far, p8 ortho width, p9 shutter 1/s,
                                              * p10 ISO, p11 overscan */
#define AGES_CAMERA_NODE_COLLISION_PUSH  11  /* p0 sphere radius, p1-3 safe position offset, p4-6 push a,b,c,
                                              * p7-9 pull a,b,c; i0 COLLISION_SAFE_*, i1 offset space,
                                              * i2 push interpolator, i3 pull interpolator; query_mask; flags COLLISION_* */
#define AGES_CAMERA_NODE_FRAMING_DOLLY   12  /* keep targets framed by moving the camera */
#define AGES_CAMERA_NODE_FRAMING_PANNING 13  /* ... by rotating it. Both: p0,p1 ideal screen position (-0.5..0.5,
                                              * x right, y up), p2-5 dead zone and p6-9 soft zone {left, top, right,
                                              * bottom} as screen fractions, p10 reframe damping, p11 low reframe
                                              * damping, p12 re-engage s, p13 disengage s, p14 movement anticipation s;
                                              * flags FRAMING_* */
#define AGES_CAMERA_NODE_SHAKE           14  /* a continuous shake: i0 shake name; p0 scale */
#define AGES_CAMERA_NODE_AUTO_FOCUS      15  /* focus on the pivot; p0 damping factor */
#define AGES_CAMERA_NODE_TYPE_COUNT      16  /* valid types are 1 .. COUNT-1 */

#define AGES_CAMERA_ATTACH_LOCATION (1u << 0)
#define AGES_CAMERA_ATTACH_ROTATION (1u << 1)

#define AGES_CAMERA_BOOM_ADDITIVE_ROTATION (1u << 0) /* add control rotation to the pose rotation */

#define AGES_CAMERA_INPUT_INVERT_YAW   (1u << 0)
#define AGES_CAMERA_INPUT_INVERT_PITCH (1u << 1)
#define AGES_CAMERA_INPUT_ABSOLUTE     (1u << 2) /* variable is radians this frame, not a rate */

#define AGES_CAMERA_AUTO_ROTATE_PIVOT_FORWARD 0
#define AGES_CAMERA_AUTO_ROTATE_VELOCITY      1

#define AGES_CAMERA_LENS_FOV         (1u << 0)
#define AGES_CAMERA_LENS_FOCAL       (1u << 1)  /* enables the physical camera; overrides FOV */
#define AGES_CAMERA_LENS_APERTURE    (1u << 2)
#define AGES_CAMERA_LENS_FOCUS       (1u << 3)
#define AGES_CAMERA_LENS_SENSOR      (1u << 4)
#define AGES_CAMERA_LENS_CLIP        (1u << 5)
#define AGES_CAMERA_LENS_ORTHO       (1u << 6)
#define AGES_CAMERA_LENS_EXPOSURE    (1u << 7)  /* shutter and ISO */
#define AGES_CAMERA_LENS_OVERSCAN    (1u << 8)

#define AGES_CAMERA_COLLISION_SAFE_PIVOT   0  /* the context pivot */
#define AGES_CAMERA_COLLISION_SAFE_JOINT   1  /* the last boom arm pivot (falls back to the context pivot) */
#define AGES_CAMERA_COLLISION_SAME_FRAME   (1u << 0) /* global layer only; ignored elsewhere */

#define AGES_CAMERA_FRAMING_LATERAL    (1u << 0)
#define AGES_CAMERA_FRAMING_VERTICAL   (1u << 1)
#define AGES_CAMERA_FRAMING_INIT_IDEAL (1u << 2) /* start at the ideal position on the first frame */

typedef struct ages_camera_node {
    int32_t  type;             /* AGES_CAMERA_NODE_* */
    uint32_t flags;            /* per type */
    uint32_t query_mask;       /* COLLISION_PUSH: host collision layer mask, passed through */
    uint32_t bind_count;       /* <= 4 */
    int32_t  i[4];
    float    p[24];
    uint32_t bind_slot[4];     /* index into p[]; a vec2/vec3/rotation variable fills consecutive slots */
    uint32_t bind_variable[4]; /* variable name id; when unset, p[] keeps the authored value */
} ages_camera_node;
AGES_ASSERT_SIZE(ages_camera_node, 160);

/* ---- blends and transitions ------------------------------------------------ */

#define AGES_CAMERA_BLEND_POP               0
#define AGES_CAMERA_BLEND_LINEAR            1
#define AGES_CAMERA_BLEND_SMOOTH            2  /* smoothstep */
#define AGES_CAMERA_BLEND_SMOOTHER          3  /* 6t^5 - 15t^4 + 10t^3 */
#define AGES_CAMERA_BLEND_EASING            4  /* `easing` */
#define AGES_CAMERA_BLEND_LOCATION_ROTATION 5  /* sub_location and sub_rotation are EASING_* */
#define AGES_CAMERA_BLEND_ORBIT             6  /* orbit about the targets, driven by sub_location (a BLEND_*) */

#define AGES_CAMERA_EASING_LINEAR      0
#define AGES_CAMERA_EASING_SINE_IN     1
#define AGES_CAMERA_EASING_SINE_OUT    2
#define AGES_CAMERA_EASING_SINE_INOUT  3
#define AGES_CAMERA_EASING_QUAD_IN     4
#define AGES_CAMERA_EASING_QUAD_OUT    5
#define AGES_CAMERA_EASING_QUAD_INOUT  6
#define AGES_CAMERA_EASING_CUBIC_IN    7
#define AGES_CAMERA_EASING_CUBIC_OUT   8
#define AGES_CAMERA_EASING_CUBIC_INOUT 9
#define AGES_CAMERA_EASING_EXPO_IN     10
#define AGES_CAMERA_EASING_EXPO_OUT    11
#define AGES_CAMERA_EASING_EXPO_INOUT  12
#define AGES_CAMERA_EASING_COUNT       13

#define AGES_CAMERA_BLEND_REVERSE (1u << 0)

typedef struct ages_camera_blend {
    int32_t  type;          /* AGES_CAMERA_BLEND_* */
    int32_t  easing;        /* AGES_CAMERA_EASING_* */
    int32_t  sub_location;
    int32_t  sub_rotation;
    float    duration;      /* seconds; <= 0 behaves as POP */
    uint32_t flags;         /* AGES_CAMERA_BLEND_REVERSE */
} ages_camera_blend;
AGES_ASSERT_SIZE(ages_camera_blend, 24);

/* How a new rig's control rotation is initialised. */
#define AGES_CAMERA_ORIENT_NONE                     0
#define AGES_CAMERA_ORIENT_CONTEXT_YAW_PITCH        1
#define AGES_CAMERA_ORIENT_PREVIOUS_YAW_PITCH       2
#define AGES_CAMERA_ORIENT_PREVIOUS_ABSOLUTE_TARGET 3  /* keep looking at the same world point */
#define AGES_CAMERA_ORIENT_PREVIOUS_RELATIVE_TARGET 4  /* ... at the same pivot-relative point */

#define AGES_CAMERA_TRANSITION_FREEZE_PREVIOUS    (1u << 0)
#define AGES_CAMERA_TRANSITION_ALLOW_MERGE        (1u << 1)
#define AGES_CAMERA_TRANSITION_OVERRIDE_ORIENT    (1u << 2)

/* The first match wins, searched in this order: the previous rig's exit
 * transitions, its set's shared transitions, the new rig's enter transitions,
 * its set's shared transitions. No match: POP. */
typedef struct ages_camera_transition {
    uint32_t from_rig;            /* rig name, 0 = any */
    uint32_t to_rig;
    uint32_t from_tag;            /* the previous rig has this tag, 0 = any */
    uint32_t to_tag;
    uint32_t flags;               /* AGES_CAMERA_TRANSITION_* */
    int32_t  initial_orientation; /* AGES_CAMERA_ORIENT_*, with OVERRIDE_ORIENT */
    ages_camera_blend blend;
} ages_camera_transition;
AGES_ASSERT_SIZE(ages_camera_transition, 48);

/* ---- rigs, shakes, director, sets ------------------------------------------ */

typedef struct ages_camera_rig {
    uint32_t name;
    int32_t  layer;                 /* AGES_CAMERA_LAYER_* */
    uint32_t first_node, node_count;
    uint32_t first_enter, enter_count; /* ranges in the set's transitions */
    uint32_t first_exit, exit_count;
    int32_t  initial_orientation;   /* AGES_CAMERA_ORIENT_* */
    uint32_t tag_count;
    uint32_t tags[4];
    uint32_t flags;                 /* reserved, 0 */
    uint32_t _pad0;
} ages_camera_rig;
AGES_ASSERT_SIZE(ages_camera_rig, 64);

#define AGES_CAMERA_CHANNEL_RIGHT   0  /* host units */
#define AGES_CAMERA_CHANNEL_UP      1
#define AGES_CAMERA_CHANNEL_FORWARD 2
#define AGES_CAMERA_CHANNEL_YAW     3  /* radians */
#define AGES_CAMERA_CHANNEL_PITCH   4
#define AGES_CAMERA_CHANNEL_ROLL    5
#define AGES_CAMERA_CHANNEL_FOV     6  /* radians, vertical */
#define AGES_CAMERA_CHANNEL_COUNT   7

#define AGES_CAMERA_OSC_WAVE   0  /* amplitude * sin(offset); offset grows by 2*pi*frequency per second */
#define AGES_CAMERA_OSC_PERLIN 1  /* amplitude * noise(offset); offset grows by frequency per second */

#define AGES_CAMERA_OSC_START_ZERO   0
#define AGES_CAMERA_OSC_START_RANDOM 1

typedef struct ages_camera_oscillator {
    int32_t  channel;        /* AGES_CAMERA_CHANNEL_* */
    int32_t  kind;           /* AGES_CAMERA_OSC_* */
    float    amplitude;
    float    frequency;      /* Hz */
    int32_t  initial_offset; /* AGES_CAMERA_OSC_START_* */
    uint32_t _pad0;
} ages_camera_oscillator;
AGES_ASSERT_SIZE(ages_camera_oscillator, 24);

#define AGES_CAMERA_PLAY_CAMERA_LOCAL 0
#define AGES_CAMERA_PLAY_WORLD        1
#define AGES_CAMERA_PLAY_USER         2  /* the rotation given at shake_start */

#define AGES_CAMERA_SHAKE_SINGLE_INSTANCE (1u << 0) /* a new start restarts the running one */

typedef struct ages_camera_shake_desc {
    uint32_t name;
    uint32_t first_oscillator, oscillator_count; /* ranges in the set's oscillators */
    int32_t  play_space;   /* AGES_CAMERA_PLAY_* */
    float    duration;     /* seconds; <= 0 = until stopped */
    float    blend_in;     /* seconds */
    float    blend_out;
    uint32_t flags;        /* AGES_CAMERA_SHAKE_* */
} ages_camera_shake_desc;
AGES_ASSERT_SIZE(ages_camera_shake_desc, 32);

/* Director: among the rules whose conditions hold for the active context, the
 * highest priority wins (the first listed on a tie). No match: default_rig.
 * view_activate_rig overrides the rules until view_deactivate_rig. */
typedef struct ages_camera_rule {
    int32_t  priority;
    uint32_t required_tag; /* the context has it, 0 = no condition */
    uint32_t blocked_tag;  /* the context has not, 0 = no condition */
    uint32_t variable;     /* a bool variable that must be true, 0 = no condition */
    uint32_t rig;          /* a MAIN-layer rig */
    uint32_t flags;        /* reserved, 0 */
} ages_camera_rule;
AGES_ASSERT_SIZE(ages_camera_rule, 24);

#define AGES_CAMERA_FOV_VERTICAL   0
#define AGES_CAMERA_FOV_HORIZONTAL 1

/* Input to set_cook. The cooked blob is self-contained and versioned; it is
 * validated again by asset_register (blobs are untrusted). BASE, GLOBAL and
 * VISUAL layer rigs of a set are active whenever one of its contexts is. */
typedef struct ages_camera_set_desc {
    uint32_t size; uint32_t version;
    const ages_camera_rig*        rigs;
    const ages_camera_node*       nodes;
    const ages_camera_transition* transitions;
    const ages_camera_shake_desc* shakes;
    const ages_camera_oscillator* oscillators;
    const ages_camera_rule*       rules;
    uint32_t rig_count, node_count, transition_count, shake_count, oscillator_count, rule_count;
    uint32_t first_shared_transition, shared_transition_count;
    uint32_t default_rig;   /* rig name, 0 = none (the view keeps its last pose) */
    int32_t  fov_axis;      /* AGES_CAMERA_FOV_*: the axis of NODE_LENS p0 */
} ages_camera_set_desc;
#define AGES_CAMERA_SET_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_camera_set_desc, 96);

/* ---- views, contexts, frame data ------------------------------------------- */

typedef struct ages_camera_view_desc {
    uint32_t size; uint32_t version;
    float    aspect;      /* width / height, > 0 */
    uint32_t flags;       /* reserved, 0 */
    uint32_t seed;        /* shake random offsets */
    uint32_t _pad0;
} ages_camera_view_desc;
#define AGES_CAMERA_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_camera_view_desc, 24);

typedef struct ages_camera_context_desc {
    uint32_t size; uint32_t version;
    uint64_t asset_id;          /* the camera set */
    ages_camera_view view;
    int32_t  priority;          /* highest wins; the newest on a tie */
    uint32_t flags;             /* reserved, 0 */
} ages_camera_context_desc;
#define AGES_CAMERA_CONTEXT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_camera_context_desc, 32);

#define AGES_CAMERA_CONTEXT_CUT      (1u << 0) /* teleported: do not damp across this frame */
#define AGES_CAMERA_CONTEXT_DISABLED (1u << 1)

/* Hot-path array element (no size header). */
typedef struct ages_camera_context_input {
    ages_camera_context context;
    ages_transform pivot;       /* host space; scale is ignored */
    ages_vec3 velocity;         /* host units per second */
    uint32_t tag_count;
    uint32_t tags[4];
    int32_t  priority;
    uint32_t flags;             /* AGES_CAMERA_CONTEXT_* */
} ages_camera_context_input;
AGES_ASSERT_SIZE(ages_camera_context_input, 96);

typedef struct ages_camera_target {
    ages_vec3 position;
    float    radius;
    float    weight;
    uint32_t _pad0;
} ages_camera_target;
AGES_ASSERT_SIZE(ages_camera_target, 24);

typedef struct ages_camera_variable_write {
    ages_camera_view view;
    ages_camera_context context; /* id 0 = view-wide */
    uint32_t variable;           /* name id */
    int32_t  type;               /* AGES_CAMERA_VAR_* */
    float    value[4];           /* bool: value[0] != 0 */
} ages_camera_variable_write;
AGES_ASSERT_SIZE(ages_camera_variable_write, 40);

#define AGES_CAMERA_VIEW_CUT (1u << 0)

typedef struct ages_camera_frame_view {
    ages_camera_view view;
    float    aspect;
    uint32_t flags;      /* AGES_CAMERA_VIEW_* */
} ages_camera_frame_view;
AGES_ASSERT_SIZE(ages_camera_frame_view, 16);

#define AGES_CAMERA_POSE_VALID        (1u << 0) /* 0 until the view has had a rig */
#define AGES_CAMERA_POSE_CUT          (1u << 1)
#define AGES_CAMERA_POSE_ORTHOGRAPHIC (1u << 2)
#define AGES_CAMERA_POSE_PHYSICAL     (1u << 3) /* use focal length and sensor size */

typedef struct ages_camera_pose {
    ages_vec3 position;
    float    fov_y;            /* radians, vertical */
    ages_quat rotation;        /* rotates host forward/up onto the camera's */
    float    target_distance;
    float    focal_length_mm;
    float    aperture;         /* f-stop */
    float    focus_distance;   /* host units */
    float    sensor_width_mm;
    float    sensor_height_mm;
    float    shutter_speed;    /* 1/s */
    float    iso;
    float    near_clip;        /* host units */
    float    far_clip;
    float    ortho_width;      /* host units */
    float    overscan;
    uint32_t flags;            /* AGES_CAMERA_POSE_* */
    uint32_t active_rig;       /* name of the newest main-layer rig */
} ages_camera_pose;
AGES_ASSERT_SIZE(ages_camera_pose, 88);

/* ---- collision queries ------------------------------------------------------ */

#define AGES_CAMERA_QUERY_NEXT_FRAME (1u << 0)
#define AGES_CAMERA_QUERY_SAME_FRAME (1u << 1)

/* A sphere sweep from `start` (safe position) to `end` (wanted camera position). */
typedef struct ages_camera_query {
    uint64_t id;                 /* echo it in the result */
    ages_camera_view view;
    ages_camera_context context; /* so the host can ignore that object's colliders */
    ages_vec3 start;
    ages_vec3 end;
    float    radius;
    uint32_t mask;               /* the node's query_mask */
    uint32_t flags;              /* AGES_CAMERA_QUERY_* */
    uint32_t _pad0;
} ages_camera_query;
AGES_ASSERT_SIZE(ages_camera_query, 64);

#define AGES_CAMERA_RESULT_HIT (1u << 0)

typedef struct ages_camera_query_result {
    uint64_t id;
    float    fraction;           /* 0..1 from start to end where the sweep first blocks */
    uint32_t flags;              /* AGES_CAMERA_RESULT_*; no HIT = fraction ignored */
} ages_camera_query_result;
AGES_ASSERT_SIZE(ages_camera_query_result, 16);

/* ---- shakes ----------------------------------------------------------------- */

typedef struct ages_camera_shake_params {
    uint32_t size; uint32_t version;
    uint64_t asset_id;
    uint32_t shake;             /* shake name in that set */
    float    scale;             /* 1 = as authored */
    int32_t  play_space;        /* AGES_CAMERA_PLAY_*, or -1 for the asset's */
    uint32_t flags;             /* reserved, 0 */
    ages_vec3 user_rotation;    /* {yaw, pitch, roll} for PLAY_USER */
    float    duration_override; /* seconds; <= 0 = the asset's */
} ages_camera_shake_params;
#define AGES_CAMERA_SHAKE_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_camera_shake_params, 48);

#define AGES_CAMERA_ATTENUATION_LINEAR    0
#define AGES_CAMERA_ATTENUATION_QUADRATIC 1

/* A shake emitted from a point, scaled for each view by its distance. */
typedef struct ages_camera_source_desc {
    uint32_t size; uint32_t version;
    uint64_t asset_id;
    uint32_t shake;
    float    inner_radius;
    float    outer_radius;
    int32_t  attenuation;       /* AGES_CAMERA_ATTENUATION_* */
    ages_vec3 position;
    float    scale;
} ages_camera_source_desc;
#define AGES_CAMERA_SOURCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_camera_source_desc, 48);

typedef struct ages_camera_source_update {
    ages_camera_source source;
    ages_vec3 position;
    float    scale;
} ages_camera_source_update;
AGES_ASSERT_SIZE(ages_camera_source_update, 24);

/* ---- events and debug ------------------------------------------------------- */

#define AGES_CAMERA_EVENT_RIG_ACTIVATED 1
#define AGES_CAMERA_EVENT_RIG_REMOVED   2
#define AGES_CAMERA_EVENT_SHAKE_ENDED   3
#define AGES_CAMERA_EVENT_CUT           4

typedef struct ages_camera_event {
    ages_camera_view view;
    uint64_t object;     /* stack entry id, or shake handle id */
    int32_t  kind;       /* AGES_CAMERA_EVENT_* */
    uint32_t name;       /* rig or shake name */
} ages_camera_event;
AGES_ASSERT_SIZE(ages_camera_event, 24);

#define AGES_CAMERA_ENTRY_FROZEN (1u << 0)
#define AGES_CAMERA_ENTRY_ACTIVE (1u << 1)

typedef struct ages_camera_debug_entry {
    uint64_t entry;
    uint32_t rig;
    int32_t  layer;
    float    blend_factor;  /* 0..1 */
    float    age;           /* seconds */
    float    push_factor;   /* collision push, 0..1 */
    uint32_t flags;         /* AGES_CAMERA_ENTRY_* */
} ages_camera_debug_entry;
AGES_ASSERT_SIZE(ages_camera_debug_entry, 32);

typedef struct ages_camera_debug_framing {
    uint64_t entry;
    float    target_x, target_y;  /* screen, -0.5..0.5, x right, y up */
    float    ideal_x, ideal_y;
    float    dead_zone[4];        /* left, top, right, bottom */
    float    soft_zone[4];
    uint32_t flags;               /* reserved, 0 */
    uint32_t _pad0;
} ages_camera_debug_framing;
AGES_ASSERT_SIZE(ages_camera_debug_framing, 64);

/* ---- function table --------------------------------------------------------- */

typedef struct ages_camera_api {
    uint32_t size; uint32_t version; /* sizeof(ages_camera_api), AGES_CAMERA_API_MINOR */

    /* ANY: fill `out` with default values of a node type, transition or shake
     * (distances authored in metres, converted to host units). */
    ages_result (AGES_CALL *default_node)(ages_plugin_ctx* ctx, int32_t type, ages_camera_node* out);
    ages_result (AGES_CALL *default_transition)(ages_plugin_ctx* ctx, ages_camera_transition* out);
    ages_result (AGES_CALL *default_shake)(ages_plugin_ctx* ctx, ages_camera_shake_desc* out);

    /* MAIN: validate and write the cooked blob. */
    ages_result (AGES_CALL *set_cook)(ages_plugin_ctx* ctx, const ages_camera_set_desc* desc, const ages_writer* out);
    /* MAIN: the blob is copied. Registering an id again replaces the set. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
    /* MAIN: contexts using it stop contributing until it is registered again. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, const ages_camera_view_desc* desc, ages_camera_view* out_view);
    /* MAIN: destroys its contexts and shakes too. */
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_camera_view view);
    /* MAIN: clear stacks, shakes, dampers and control rotation. */
    ages_result (AGES_CALL *view_reset)(ages_plugin_ctx* ctx, ages_camera_view view);
    /* MAIN: run this rig of the context's set instead of the director rules. */
    ages_result (AGES_CALL *view_activate_rig)(ages_plugin_ctx* ctx, ages_camera_view view,
                                               ages_camera_context context, uint32_t rig);
    ages_result (AGES_CALL *view_deactivate_rig)(ages_plugin_ctx* ctx, ages_camera_view view);
    ages_result (AGES_CALL *view_set_control_rotation)(ages_plugin_ctx* ctx, ages_camera_view view,
                                                       const ages_vec3* yaw_pitch_roll);

    /* MAIN */
    ages_result (AGES_CALL *context_create)(ages_plugin_ctx* ctx, const ages_camera_context_desc* desc,
                                            ages_camera_context* out_context);
    ages_result (AGES_CALL *context_destroy)(ages_plugin_ctx* ctx, ages_camera_context context);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *contexts_update)(ages_plugin_ctx* ctx, const ages_camera_context_input* inputs, uint32_t count);
    /* MAIN: count <= AGES_CAMERA_MAX_TARGETS; 0 = frame the pivot. */
    ages_result (AGES_CALL *context_set_targets)(ages_plugin_ctx* ctx, ages_camera_context context,
                                                 const ages_camera_target* targets, uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *variables_write)(ages_plugin_ctx* ctx, const ages_camera_variable_write* writes, uint32_t count);

    /* MAIN */
    ages_result (AGES_CALL *shake_start)(ages_plugin_ctx* ctx, ages_camera_view view,
                                         const ages_camera_shake_params* params, ages_camera_shake* out_shake);
    ages_result (AGES_CALL *shake_stop)(ages_plugin_ctx* ctx, ages_camera_shake shake, uint32_t immediately);
    ages_result (AGES_CALL *source_create)(ages_plugin_ctx* ctx, const ages_camera_source_desc* desc,
                                           ages_camera_source* out_source);
    ages_result (AGES_CALL *source_destroy)(ages_plugin_ctx* ctx, ages_camera_source source);
    ages_result (AGES_CALL *sources_update)(ages_plugin_ctx* ctx, const ages_camera_source_update* updates, uint32_t count);

    /* MAIN: starts a frame over these views (no view twice). dt >= 0. */
    ages_result (AGES_CALL *frame_begin)(ages_plugin_ctx* ctx, float dt, const ages_camera_frame_view* views, uint32_t count);
    /* RANGE: [begin, end) indexes frame_begin's views. */
    ages_result (AGES_CALL *evaluate_range)(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end);
    /* MAIN: queries with any of `flags` (AGES_CAMERA_QUERY_*). On
     * AGES_ERR_BUFFER_TOO_SMALL, *out_count holds the required count. */
    ages_result (AGES_CALL *queries_read)(ages_plugin_ctx* ctx, uint32_t flags, ages_camera_query* out, uint32_t capacity,
                                          uint32_t* out_count);
    /* MAIN: unknown ids are ignored. */
    ages_result (AGES_CALL *queries_submit)(ages_plugin_ctx* ctx, const ages_camera_query_result* results, uint32_t count);
    /* RANGE: finishes the views: same-frame collision, visual layer, shakes. */
    ages_result (AGES_CALL *resolve_range)(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end);
    /* MAIN: poses in frame_begin's order (pose_count >= its count); events may
     * be null with capacity 0 (then they are dropped). */
    ages_result (AGES_CALL *frame_end)(ages_plugin_ctx* ctx, ages_camera_pose* out_poses, uint32_t pose_count,
                                       ages_camera_event* out_events, uint32_t event_capacity, uint32_t* out_event_count);

    /* READ */
    ages_result (AGES_CALL *poses_read)(ages_plugin_ctx* ctx, const ages_camera_view* views, ages_camera_pose* out_poses,
                                        uint32_t count);
    ages_result (AGES_CALL *control_rotation_read)(ages_plugin_ctx* ctx, ages_camera_view view, ages_vec3* out_yaw_pitch_roll);
    ages_result (AGES_CALL *debug_stack)(ages_plugin_ctx* ctx, ages_camera_view view, ages_camera_debug_entry* out,
                                         uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *debug_framing)(ages_plugin_ctx* ctx, ages_camera_view view, ages_camera_debug_framing* out,
                                           uint32_t capacity, uint32_t* out_count);
} ages_camera_api;
AGES_ASSERT_SIZE(ages_camera_api, 8 + 32 * 8);

AGES_END_C

#endif /* AGES_CAMERA_H */
