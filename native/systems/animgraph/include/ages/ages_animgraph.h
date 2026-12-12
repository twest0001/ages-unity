/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_animgraph.h - ages_animgraph: the animation graph runtime.
 *
 * Lead-owned contract (docs/systems/animgraph/DESIGN.md). Append-only within API
 * major 1 once the first build ships. Our own code (not derived from Unreal
 * Engine source). Engine-neutral.
 *
 * What it does: cooks blend profiles, blend spaces, montages and animation
 * graphs into blobs; runs graph "instances", one per character, that blend
 * clips, run state machines, play montages in slots, keep sync groups in step
 * and write a pose, root motion, curves and events. Skeletons, clips and masks
 * are the blobs of ages_anim_types.h, cooked by ages_anim and registered here
 * under the same ids. Pose conventions are those of ages_anim_types.h.
 *
 * Function markings (docs/ARCHITECTURE.md section 4):
 *   MAIN  - one thread at a time per context (the host's main/game thread).
 *   READ  - any thread, concurrently with other READ and RANGE calls, never
 *           concurrently with MAIN calls that change the same objects.
 *   RANGE - job-safe batch over [begin, end); may run on many workers at once
 *           with disjoint ranges; never calls back into the host except
 *           mem_alloc(AGES_MEM_TEMP)/mem_free and the optional profile hooks.
 *   ANY   - pure function of its arguments and immutable assets; any thread.
 * All pointers are borrowed for the duration of the call unless stated.
 */
#ifndef AGES_ANIMGRAPH_H
#define AGES_ANIMGRAPH_H

#include "ages/ages_anim_types.h"

AGES_BEGIN_C

#define AGES_ANIMGRAPH_SYSTEM_NAME  "animgraph"
#define AGES_ANIMGRAPH_API_MAJOR    1u
#define AGES_ANIMGRAPH_API_MINOR    0u
#define AGES_ANIMGRAPH_STATE_SCHEMA 1u

/* Cook found errors in the description; the diagnostics array says which. */
#define AGES_ANIMGRAPH_ERR_INVALID_DESC (-100)

/* State chunks (ages_plugin.h state blob). */
#define AGES_ANIMGRAPH_CHUNK_INSTANCES AGES_FOURCC('A','G','I','N') /* REQUIRED */

/* ---- assets ------------------------------------------------------------------- *
 * Blobs follow ages_anim_types.h: ages_asset_header, references by content hash,
 * host-chosen ids. Register order: skeleton; clips, masks, blend profiles; blend
 * spaces, montages; graphs. */
#define AGES_ASSET_BLEND_PROFILE AGES_FOURCC('A','B','P','F')
#define AGES_ASSET_BLEND_SPACE   AGES_FOURCC('A','B','S','P')
#define AGES_ASSET_MONTAGE       AGES_FOURCC('A','M','N','T')
#define AGES_ASSET_ANIM_GRAPH    AGES_FOURCC('A','G','R','F')

#define AGES_ANIMGRAPH_BLOB_VERSION 1u /* all four kinds */

/* ---- limits ------------------------------------------------------------------- */
#define AGES_ANIMGRAPH_MAX_NODES           1024u
#define AGES_ANIMGRAPH_MAX_NODE_INPUTS     16u
#define AGES_ANIMGRAPH_MAX_PARAMS          256u
#define AGES_ANIMGRAPH_MAX_MACHINES        32u
#define AGES_ANIMGRAPH_MAX_STATES          256u  /* per machine */
#define AGES_ANIMGRAPH_MAX_TRANSITIONS     2048u /* per graph */
#define AGES_ANIMGRAPH_MAX_CONDITIONS      8192u /* per graph */
#define AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS 4u /* stacked blends per machine */
#define AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS 4u
#define AGES_ANIMGRAPH_MAX_BLEND_SAMPLES   256u
#define AGES_ANIMGRAPH_MAX_SECTIONS        64u   /* per montage */
#define AGES_ANIMGRAPH_MAX_SLOT_TRACKS     8u    /* per montage */
#define AGES_ANIMGRAPH_MAX_MONTAGES        8u    /* live montage instances per graph instance */
#define AGES_ANIMGRAPH_MAX_SYNC_GROUPS     16u   /* per graph */

AGES_DEFINE_HANDLE(ages_animgraph_instance);

/* ---- blend profile ------------------------------------------------------------ *
 * A per-bone factor that changes how fast each bone takes part in a transition. */
#define AGES_BLEND_PROFILE_TIME   0 /* factor scales the blend time of the bone */
#define AGES_BLEND_PROFILE_WEIGHT 1 /* factor scales the blend weight of the bone */

typedef struct ages_blend_profile_desc {
    uint32_t size; uint32_t version;      /* AGES_BLEND_PROFILE_DESC_VERSION */
    int32_t  mode;                        /* AGES_BLEND_PROFILE_* */
    uint32_t entry_count;
    const int32_t* bones;                 /* [entry_count] */
    const float*   factors;               /* [entry_count] > 0; bones not listed have 1 */
} ages_blend_profile_desc;
#define AGES_BLEND_PROFILE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_blend_profile_desc, 32);

/* ---- blend space ---------------------------------------------------------------- */
#define AGES_BLEND_AXIS_WRAP 1u /* the input wraps (e.g. a heading angle) */

typedef struct ages_blend_axis {
    float    min_value;
    float    max_value;
    float    smoothing_time;              /* seconds; 0 = follow the input exactly */
    float    snap_divisions;              /* 0 = none; else cook snaps samples to this grid */
    uint32_t flags;                       /* AGES_BLEND_AXIS_* */
    int32_t  smoothing_kind;              /* AGES_EASE_* */
} ages_blend_axis;
AGES_ASSERT_SIZE(ages_blend_axis, 24);

typedef struct ages_blend_sample {
    ages_asset_id clip;
    float    x;
    float    y;                           /* ignored in 1D */
    float    rate;                        /* playback rate of this sample */
    uint32_t _pad0;
} ages_blend_sample;
AGES_ASSERT_SIZE(ages_blend_sample, 24);

#define AGES_BLEND_SPACE_AIM_OFFSET 1u /* samples are additive, applied as mesh-space rotations */

typedef struct ages_blend_space_desc {
    uint32_t size; uint32_t version;      /* AGES_BLEND_SPACE_DESC_VERSION */
    uint32_t dimensions;                  /* 1 or 2 */
    uint32_t flags;                       /* AGES_BLEND_SPACE_* */
    ages_blend_axis axis_x;
    ages_blend_axis axis_y;
    float    weight_speed;                /* per-sample weight smoothing, 1/s; 0 = off */
    uint32_t sample_count;                /* 1..AGES_ANIMGRAPH_MAX_BLEND_SAMPLES */
    const ages_blend_sample* samples;     /* [sample_count] */
} ages_blend_space_desc;
#define AGES_BLEND_SPACE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_blend_space_desc, 80);

typedef struct ages_blend_weight {
    uint32_t sample;
    float    weight;
} ages_blend_weight;
AGES_ASSERT_SIZE(ages_blend_weight, 8);

/* ---- montage ------------------------------------------------------------------- */
typedef struct ages_montage_segment {
    ages_asset_id clip;
    uint32_t slot_track;                  /* index into the desc's slot names */
    uint32_t loop_count;                  /* >= 1 */
    float    start_time;                  /* position in the montage, seconds */
    float    clip_start;                  /* seconds in the clip */
    float    clip_end;                    /* seconds in the clip, > clip_start */
    float    rate;                        /* > 0 */
} ages_montage_segment;
AGES_ASSERT_SIZE(ages_montage_segment, 32);

typedef struct ages_montage_section {
    uint32_t name_id;                     /* unique within the montage */
    float    start_time;                  /* seconds; sections are sorted and the first is 0 */
    int32_t  next_section;                /* index, may be itself (loop); -1 = montage ends */
    uint32_t _pad0;
} ages_montage_section;
AGES_ASSERT_SIZE(ages_montage_section, 16);

#define AGES_MONTAGE_NO_AUTO_BLEND_OUT 1u /* hold the last pose until stopped */
#define AGES_MONTAGE_ROOT_MOTION       2u /* the montage's root motion replaces the graph's */

typedef struct ages_montage_desc {
    uint32_t size; uint32_t version;      /* AGES_MONTAGE_DESC_VERSION */
    uint32_t flags;                       /* AGES_MONTAGE_* */
    uint32_t slot_track_count;            /* 1..AGES_ANIMGRAPH_MAX_SLOT_TRACKS */
    uint32_t segment_count;
    uint32_t section_count;               /* 1..AGES_ANIMGRAPH_MAX_SECTIONS */
    uint32_t event_count;
    uint32_t group_name_id;               /* playing a montage stops others of the same group */
    const uint32_t* slot_name_ids;        /* [slot_track_count] */
    const ages_montage_segment* segments; /* [segment_count] */
    const ages_montage_section* sections; /* [section_count] */
    const ages_clip_event* events;        /* [event_count], times in montage seconds */
    ages_asset_id blend_in_profile;       /* 0 = none */
    ages_asset_id blend_out_profile;      /* 0 = none */
    float    blend_in_time;
    float    blend_out_time;
    int32_t  blend_in_ease;               /* AGES_EASE_* */
    int32_t  blend_out_ease;              /* AGES_EASE_* */
    float    blend_out_trigger_time;      /* seconds before the end; < 0 = blend_out_time */
    uint32_t sync_group;                  /* ages_name_id, 0 = none */
} ages_montage_desc;
#define AGES_MONTAGE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_montage_desc, 104);

typedef struct ages_montage_info {
    uint32_t size; uint32_t version;      /* AGES_MONTAGE_INFO_VERSION */
    float    duration;
    uint32_t section_count;
    uint32_t slot_track_count;
    uint32_t group_name_id;
} ages_montage_info;
#define AGES_MONTAGE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_montage_info, 24);

/* ---- graph --------------------------------------------------------------------- *
 * A graph is a flat array of nodes. Node i may only take inputs with an index
 * below i, so one forward pass evaluates it; the last node is the OUTPUT. A node
 * may feed several parents (that is the cached pose).
 *
 * params[] are parameter indices (-1 = use the constant in values[]). Which slot
 * means what depends on the kind and is listed beside it. extra_first/extra_count
 * index the pool the kind uses (ints, floats, bone_filters or machines). */
#define AGES_AG_NODE_OUTPUT         1  /* 1 input */
#define AGES_AG_NODE_CLIP           2  /* asset = clip. params: 0 rate, 1 time (EXPLICIT_TIME);
                                        * values: 0 rate, 1 start time. name_id = sync group */
#define AGES_AG_NODE_REF_POSE       3
#define AGES_AG_NODE_EXTERNAL_POSE  4  /* name_id = input name; the host supplies the pose */
#define AGES_AG_NODE_BLEND          5  /* inputs A, B. params: 0 alpha; values: 0 alpha, 1 scale (0 = 1), 2 bias */
#define AGES_AG_NODE_BLEND_MULTI    6  /* n inputs; ints[extra]: weight parameter per input */
#define AGES_AG_NODE_BLEND_LIST     7  /* n inputs; params: 0 index (int or bool);
                                        * floats[extra]: blend time per input; values: 1 AGES_EASE_*;
                                        * asset = blend profile or 0 */
#define AGES_AG_NODE_ADDITIVE       8  /* inputs base, additive. params: 0 alpha; values: 0 alpha */
#define AGES_AG_NODE_MAKE_ADDITIVE  9  /* inputs pose, base: output = pose - base */
#define AGES_AG_NODE_LAYERED        10 /* input 0 base, inputs 1.. layers; ints[extra]: weight parameter
                                        * per layer (-1 = 1); bone_filters[] with .node = this node */
#define AGES_AG_NODE_BLEND_SPACE    11 /* asset = blend space. params: 0 x, 1 y, 2 rate, 3 time (0..1);
                                        * values: 0 x, 1 y, 2 rate. name_id = sync group. An aim offset
                                        * outputs an additive pose: feed it to an ADDITIVE node with
                                        * MESH_SPACE. A rate constant of 0 means 1 (also for CLIP). */
#define AGES_AG_NODE_STATE_MACHINE  12 /* extra_first = machine index; no inputs (states name theirs) */
#define AGES_AG_NODE_SLOT           13 /* 1 input (the source); name_id = slot name */
#define AGES_AG_NODE_BONE_MODIFY    14 /* 1 input. params: 0 alpha, 1..3 translation; ints[extra]: bone */
#define AGES_AG_NODE_TWO_BONE_IK    15 /* 1 input. params: 0 alpha, 1..3 target (model space);
                                        * ints[extra]: tip bone; floats[extra]: pole vector x, y, z */
#define AGES_AG_NODE_LOOK_AT        16 /* 1 input. params: 0 alpha, 1..3 target (model space);
                                        * ints[extra]: bone; floats[extra]: aim axis x, y, z, clamp radians */

#define AGES_AG_FLAG_LOOP           1u  /* CLIP, BLEND_SPACE */
#define AGES_AG_FLAG_EXPLICIT_TIME  2u  /* CLIP, BLEND_SPACE: evaluate at the time parameter */
#define AGES_AG_FLAG_MESH_SPACE     4u  /* ADDITIVE, LAYERED: blend rotations in model space */
#define AGES_AG_FLAG_RESET_ON_RELEVANT 8u /* restart players when weight rises from 0 */

#define AGES_AG_SYNC_CAN_LEAD      0u
#define AGES_AG_SYNC_FOLLOWER      1u
#define AGES_AG_SYNC_LEADER        2u

typedef struct ages_ag_node {
    int32_t  kind;                        /* AGES_AG_NODE_* */
    uint32_t flags;                       /* AGES_AG_FLAG_* */
    uint32_t first_input;                 /* into desc.inputs */
    uint32_t input_count;
    int32_t  params[4];                   /* parameter index or -1 */
    float    values[4];                   /* constants */
    ages_asset_id asset;
    uint32_t name_id;
    uint32_t sync_role;                   /* AGES_AG_SYNC_* */
    uint32_t extra_first;
    uint32_t extra_count;
} ages_ag_node;
AGES_ASSERT_SIZE(ages_ag_node, 72);

typedef struct ages_ag_bone_filter {
    uint32_t node;                        /* the LAYERED node */
    uint32_t layer;                       /* 0 = its first layer input */
    int32_t  bone;                        /* branch root */
    int32_t  blend_depth;                 /* N > 0: the weight starts at 1/N on `bone` and reaches 1
                                           * N-1 bones below it; 0 = full at once; negative:
                                           * subtracts from earlier filters (-1 removes the branch) */
} ages_ag_bone_filter;
AGES_ASSERT_SIZE(ages_ag_bone_filter, 16);

#define AGES_AG_PARAM_FLOAT   0
#define AGES_AG_PARAM_INT     1
#define AGES_AG_PARAM_BOOL    2
#define AGES_AG_PARAM_TRIGGER 3 /* set to 1; cleared when a transition that tests it is taken */

typedef struct ages_ag_param {
    uint32_t name_id;
    int32_t  type;                        /* AGES_AG_PARAM_* */
    float    default_value;
} ages_ag_param;
AGES_ASSERT_SIZE(ages_ag_param, 12);

#define AGES_AG_MACHINE_NO_RESET 1u /* keep the active state while not relevant */
/* Defaults follow the reference behaviour: a new transition out of the destination state may start
 * while a blend runs (unless the running one is NON_INTERRUPTIBLE), transitions are looked for before
 * the running blends advance (a new blend gets this frame's time), and a transition taken on the first
 * update of the machine switches at once. These bits keep the earlier behaviour as options. */
#define AGES_AG_MACHINE_EXPLICIT_INTERRUPT   2u /* only a blend whose transition has INTERRUPTIBLE may be
                                                 * interrupted; NON_INTERRUPTIBLE is ignored */
#define AGES_AG_MACHINE_ADVANCE_FIRST        4u /* advance the running blends before looking for
                                                 * transitions: a new blend starts at zero */
#define AGES_AG_MACHINE_BLEND_ON_FIRST       8u /* blend a transition taken on the first update */

typedef struct ages_ag_machine {
    uint32_t name_id;
    uint32_t first_state;                 /* into desc.states */
    uint32_t state_count;
    uint32_t entry_state;                 /* relative to first_state */
    uint32_t max_transitions_per_frame;   /* 0 = 3 */
    uint32_t flags;                       /* AGES_AG_MACHINE_* */
} ages_ag_machine;
AGES_ASSERT_SIZE(ages_ag_machine, 24);

#define AGES_AG_STATE_CONDUIT          1u /* no pose; passed through when a way out is open */
#define AGES_AG_STATE_RESET_ON_ENTRY   2u

typedef struct ages_ag_state {
    uint32_t name_id;
    int32_t  output_node;                 /* node whose pose is this state; -1 for a conduit.
                                           * Must be below the machine's node. */
    uint32_t first_transition;            /* into desc.transitions, the exits of this state */
    uint32_t transition_count;
    uint32_t flags;                       /* AGES_AG_STATE_* */
} ages_ag_state;
AGES_ASSERT_SIZE(ages_ag_state, 20);

#define AGES_AG_TRANSITION_AUTOMATIC     1u /* also fires when the source state's main clip has
                                             * `duration` seconds left */
#define AGES_AG_TRANSITION_INERTIALIZE   2u /* switch at once and report an inertialization request */
#define AGES_AG_TRANSITION_INTERRUPTIBLE 4u /* only read with MACHINE_EXPLICIT_INTERRUPT: a later
                                             * transition may start while this one blends */
#define AGES_AG_TRANSITION_NON_INTERRUPTIBLE 8u /* no later transition starts until this blend ends */

typedef struct ages_ag_transition {
    uint32_t to_state;                    /* relative to the machine's first_state */
    uint32_t first_condition;             /* into desc.conditions */
    uint32_t condition_count;             /* 0 only with AUTOMATIC */
    int32_t  priority;                    /* lower is checked first */
    float    duration;                    /* blend seconds */
    int32_t  ease;                        /* AGES_EASE_* */
    uint32_t flags;                       /* AGES_AG_TRANSITION_* */
    uint32_t event_name_id;               /* raised when taken, 0 = none */
    ages_asset_id blend_profile;          /* 0 = none */
} ages_ag_transition;
AGES_ASSERT_SIZE(ages_ag_transition, 40);

#define AGES_AG_COND_PARAM             0  /* params[param] op value */
#define AGES_AG_COND_TIME_IN_STATE     1  /* seconds op value */
#define AGES_AG_COND_TIME_LEFT         2  /* seconds left in the state's main clip op value */
#define AGES_AG_COND_FRACTION_LEFT     3  /* 0..1 left of the state's main clip op value */
#define AGES_AG_COND_SLOT_ACTIVE       4  /* 1 if slot name_id has a montage, else 0, op value */
#define AGES_AG_COND_CURVE             5  /* curve name_id in the last frame's output curves, op value */

#define AGES_AG_OP_EQ 0
#define AGES_AG_OP_NE 1
#define AGES_AG_OP_LT 2
#define AGES_AG_OP_LE 3
#define AGES_AG_OP_GT 4
#define AGES_AG_OP_GE 5

typedef struct ages_ag_condition {
    int32_t  kind;                        /* AGES_AG_COND_* */
    int32_t  op;                          /* AGES_AG_OP_* */
    int32_t  param;                       /* PARAM: parameter index; else -1 */
    uint32_t group;                       /* conditions of one group are ANDed, groups are ORed;
                                           * a transition's conditions are sorted by group */
    float    value;
    uint32_t name_id;                     /* SLOT_ACTIVE, CURVE */
} ages_ag_condition;
AGES_ASSERT_SIZE(ages_ag_condition, 24);

typedef struct ages_anim_graph_desc {
    uint32_t size; uint32_t version;      /* AGES_ANIM_GRAPH_DESC_VERSION */
    uint32_t param_count;
    uint32_t node_count;
    uint32_t input_count;
    uint32_t machine_count;
    uint32_t state_count;
    uint32_t transition_count;
    uint32_t condition_count;
    uint32_t bone_filter_count;
    uint32_t int_count;
    uint32_t float_count;
    const ages_ag_param* params;
    const ages_ag_node* nodes;
    const int32_t* inputs;                /* node indices */
    const ages_ag_machine* machines;
    const ages_ag_state* states;
    const ages_ag_transition* transitions;
    const ages_ag_condition* conditions;
    const ages_ag_bone_filter* bone_filters;
    const int32_t* ints;
    const float* floats;
} ages_anim_graph_desc;
#define AGES_ANIM_GRAPH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_anim_graph_desc, 128);

/* One cook problem. Indices are -1 when they do not apply. */
#define AGES_AG_DIAG_WARNING 1
#define AGES_AG_DIAG_ERROR   2

typedef struct ages_ag_diagnostic {
    int32_t  severity;                    /* AGES_AG_DIAG_* */
    int32_t  node;
    int32_t  machine;
    int32_t  state;
    int32_t  transition;
    char     message[108];                /* UTF-8, NUL-terminated */
} ages_ag_diagnostic;
AGES_ASSERT_SIZE(ages_ag_diagnostic, 128);

typedef struct ages_anim_graph_info {
    uint32_t size; uint32_t version;      /* AGES_ANIM_GRAPH_INFO_VERSION */
    uint64_t skeleton_hash;
    uint32_t bone_count;
    uint32_t param_count;
    uint32_t node_count;
    uint32_t machine_count;
    uint32_t external_input_count;
    uint32_t _pad0;
    uint32_t external_name_ids[AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS]; /* in input order */
} ages_anim_graph_info;
#define AGES_ANIM_GRAPH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_anim_graph_info, 56);

/* ---- instances and input ------------------------------------------------------- */
typedef struct ages_animgraph_instance_desc {
    uint32_t size; uint32_t version;      /* AGES_ANIMGRAPH_INSTANCE_DESC_VERSION */
    ages_asset_id graph;
    uint64_t user_data;                   /* echoed in this instance's events */
    const uint32_t* curve_name_ids;       /* [curve_count] output curve layout (copied) */
    uint32_t curve_count;                 /* 0..AGES_ANIM_MAX_CURVES */
    uint32_t flags;                       /* reserved, 0 */
} ages_animgraph_instance_desc;
#define AGES_ANIMGRAPH_INSTANCE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_animgraph_instance_desc, 40);

typedef struct ages_animgraph_param_cmd {
    ages_animgraph_instance instance;
    uint32_t name_id;
    float    value;                       /* int and bool are exact below 2^24 */
} ages_animgraph_param_cmd;
AGES_ASSERT_SIZE(ages_animgraph_param_cmd, 16);

#define AGES_MONTAGE_CMD_PLAY             1 /* time = start position; blend_time < 0 = asset's */
#define AGES_MONTAGE_CMD_STOP             2 /* montage 0 = every montage; blend_time < 0 = asset's */
#define AGES_MONTAGE_CMD_PAUSE            3
#define AGES_MONTAGE_CMD_RESUME           4
#define AGES_MONTAGE_CMD_JUMP_TO_SECTION  5 /* section */
#define AGES_MONTAGE_CMD_SET_NEXT_SECTION 6 /* section -> next_section */
#define AGES_MONTAGE_CMD_SET_RATE         7 /* rate */
#define AGES_MONTAGE_CMD_SET_POSITION     8 /* time */

typedef struct ages_animgraph_montage_cmd {
    ages_animgraph_instance instance;
    ages_asset_id montage;
    int32_t  command;                     /* AGES_MONTAGE_CMD_* */
    uint32_t section;                     /* section name id, 0 = none */
    uint32_t next_section;                /* section name id, 0 = end */
    float    time;                        /* seconds */
    float    rate;                        /* PLAY, SET_RATE; may be negative */
    float    blend_time;                  /* seconds */
} ages_animgraph_montage_cmd;
AGES_ASSERT_SIZE(ages_animgraph_montage_cmd, 40);

/* ---- frame --------------------------------------------------------------------- *
 * Events are ages_anim_event. Clip events keep their AGES_CLIP_EVENT_* kind. The
 * graph adds the kinds below (phase AGES_ANIM_EVENT_INSTANT): clip = the montage
 * or graph asset, name_id = the section, state or transition event name. */
#define AGES_AG_EVENT_MONTAGE_STARTED       100
#define AGES_AG_EVENT_MONTAGE_BLENDING_OUT  101
#define AGES_AG_EVENT_MONTAGE_ENDED         102 /* ran to its end */
#define AGES_AG_EVENT_MONTAGE_INTERRUPTED   103 /* stopped or replaced */
#define AGES_AG_EVENT_STATE_ENTERED         110
#define AGES_AG_EVENT_STATE_LEFT            111
#define AGES_AG_EVENT_TRANSITION            112

typedef struct ages_animgraph_inertialize_request {
    float    duration;                    /* seconds; <= 0 = no request this frame */
    uint32_t _pad0;
    ages_asset_id blend_profile;          /* 0 = none */
} ages_animgraph_inertialize_request;
AGES_ASSERT_SIZE(ages_animgraph_inertialize_request, 16);

#define AGES_ANIMGRAPH_FRAME_OUT_MODEL  1u /* write MODEL-space poses (default LOCAL) */
#define AGES_ANIMGRAPH_FRAME_NO_EVENTS  2u
#define AGES_ANIMGRAPH_FRAME_NO_ADVANCE 4u /* evaluate without advancing time (dt ignored) */

/* One frame of work for evaluate_range. Item i = instances[i]. Every output array
 * is caller-owned and written only at item i's offsets, so disjoint ranges never
 * touch the same bytes. Instances in one range must be distinct. Root motion is
 * the delta over this frame in the root bone's space at the start of the frame.
 * If more than max_events_per_instance events fire, the rest are dropped and
 * event_counts[i] = max + 1. */
typedef struct ages_animgraph_frame {
    uint32_t size; uint32_t version;      /* AGES_ANIMGRAPH_FRAME_VERSION */
    float    dt;                          /* seconds */
    uint32_t flags;                       /* AGES_ANIMGRAPH_FRAME_* */
    const ages_animgraph_instance* instances; /* [instance_count] */
    uint64_t instance_count;
    ages_transform* poses;                /* output poses, concatenated */
    const uint32_t* pose_offsets;         /* [instance_count] */
    const ages_transform* external_poses; /* LOCAL poses of external inputs, or null */
    const uint32_t* external_offsets;     /* [instance_count] first pose of item i's inputs; its
                                           * graph's inputs follow each other, bone_count each */
    const ages_transform* external_root_motion; /* [instance_count *
                                           * AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS] or null */
    ages_transform* root_motion;          /* [instance_count] or null */
    float*          curves;               /* output curves or null */
    const uint32_t* curve_offsets;        /* [instance_count] or null */
    ages_anim_event* events;              /* [instance_count * max_events_per_instance] or null */
    uint32_t*       event_counts;         /* [instance_count] or null */
    ages_animgraph_inertialize_request* inertialize; /* [instance_count] or null */
    uint32_t max_events_per_instance;
    uint32_t _pad0;
} ages_animgraph_frame;
#define AGES_ANIMGRAPH_FRAME_VERSION 1u
AGES_ASSERT_SIZE(ages_animgraph_frame, 128);

/* ---- debug readback ------------------------------------------------------------ */
typedef struct ages_animgraph_node_state {
    float    weight;                      /* final weight in the last evaluated frame */
    float    time;                        /* player time in seconds, else 0 */
} ages_animgraph_node_state;
AGES_ASSERT_SIZE(ages_animgraph_node_state, 8);

typedef struct ages_animgraph_machine_state {
    uint32_t state;                       /* active state, relative to first_state */
    uint32_t previous_state;              /* the state being blended out, or the same */
    float    transition_alpha;            /* 1 = no blend running */
    float    time_in_state;
} ages_animgraph_machine_state;
AGES_ASSERT_SIZE(ages_animgraph_machine_state, 16);

typedef struct ages_animgraph_montage_state {
    ages_asset_id montage;
    float    position;
    float    rate;
    float    weight;
    uint32_t section;                     /* section name id */
    uint32_t next_section;                /* section name id, 0 = end */
    uint32_t flags;                       /* AGES_MONTAGE_STATE_* */
} ages_animgraph_montage_state;
#define AGES_MONTAGE_STATE_PAUSED       1u
#define AGES_MONTAGE_STATE_BLENDING_OUT 2u
AGES_ASSERT_SIZE(ages_animgraph_montage_state, 32);

/* ---- the function table (ages_plugin_desc.api) --------------------------------- */
typedef struct ages_animgraph_api {
    uint32_t size; uint32_t version;      /* version = AGES_ANIMGRAPH_API_MINOR */

    /* -- assets (skeleton, clip, mask, blend profile, blend space, montage, graph) -- */
    /* MAIN. Validates the blob fully, then makes it available under `id`.
     * AGES_ERR_STATE if `id` is in use, AGES_ERR_NOT_FOUND if a referenced blob
     * is not registered, AGES_ERR_CORRUPT_DATA / AGES_ERR_VERSION on a bad blob. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id,
                                            const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN. AGES_ERR_STATE while another asset or an instance uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* READ. */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out);

    /* -- cooking (ANY; offline/editor; the blob is streamed to `out`) -- */
    ages_result (AGES_CALL *blend_profile_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                                const ages_blend_profile_desc* desc,
                                                const ages_writer* out);
    /* Clips must be registered and cooked for `skeleton`. */
    ages_result (AGES_CALL *blend_space_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                              const ages_blend_space_desc* desc,
                                              const ages_writer* out);
    ages_result (AGES_CALL *montage_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                          const ages_montage_desc* desc, const ages_writer* out);
    /* Referenced assets must be registered. Writes up to diag_capacity problems;
     * *diag_count (optional) = how many were found. Any error:
     * AGES_ANIMGRAPH_ERR_INVALID_DESC and nothing is written to `out`. */
    ages_result (AGES_CALL *graph_cook)(ages_plugin_ctx* ctx, ages_asset_id skeleton,
                                        const ages_anim_graph_desc* desc, const ages_writer* out,
                                        ages_ag_diagnostic* diags, uint32_t diag_capacity,
                                        uint32_t* diag_count);

    /* -- queries (READ) -- */
    ages_result (AGES_CALL *graph_info)(ages_plugin_ctx* ctx, ages_asset_id graph,
                                        ages_anim_graph_info* out);
    ages_result (AGES_CALL *graph_param)(ages_plugin_ctx* ctx, ages_asset_id graph,
                                         uint32_t index, ages_ag_param* out);
    /* Sample weights at (x, y), unsmoothed (editor preview).
     * AGES_ERR_BUFFER_TOO_SMALL with *out_count = needed. */
    ages_result (AGES_CALL *blend_space_weights)(ages_plugin_ctx* ctx, ages_asset_id blend_space,
                                                 float x, float y, ages_blend_weight* out,
                                                 uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *montage_info)(ages_plugin_ctx* ctx, ages_asset_id montage,
                                          ages_montage_info* out);

    /* -- instances (MAIN) -- */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx,
                                             const ages_animgraph_instance_desc* desc,
                                             ages_animgraph_instance* out);
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx,
                                              ages_animgraph_instance instance);
    /* Parameters to defaults, machines to entry states, montages dropped. */
    ages_result (AGES_CALL *instance_reset)(ages_plugin_ctx* ctx, ages_animgraph_instance instance);

    /* -- input (MAIN; applied in array order, taking effect in the next frame) --
     * Bad entries are skipped; *out_failed (optional) counts them and the first
     * error is returned. */
    ages_result (AGES_CALL *set_params)(ages_plugin_ctx* ctx, const ages_animgraph_param_cmd* cmds,
                                        uint32_t count, uint32_t* out_failed);
    ages_result (AGES_CALL *montage_commands)(ages_plugin_ctx* ctx,
                                              const ages_animgraph_montage_cmd* cmds,
                                              uint32_t count, uint32_t* out_failed);

    /* -- frame (RANGE over frame->instances) -- */
    void (AGES_CALL *evaluate_range)(ages_plugin_ctx* ctx, const ages_animgraph_frame* frame,
                                     uint32_t begin, uint32_t end, uint32_t worker_index);

    /* -- readback (READ). Copy up to capacity; *out_count = total -- */
    ages_result (AGES_CALL *instance_nodes)(ages_plugin_ctx* ctx, ages_animgraph_instance instance,
                                            ages_animgraph_node_state* out, uint32_t capacity,
                                            uint32_t* out_count);
    ages_result (AGES_CALL *instance_machines)(ages_plugin_ctx* ctx,
                                               ages_animgraph_instance instance,
                                               ages_animgraph_machine_state* out,
                                               uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *instance_montages)(ages_plugin_ctx* ctx,
                                               ages_animgraph_instance instance,
                                               ages_animgraph_montage_state* out,
                                               uint32_t capacity, uint32_t* out_count);
} ages_animgraph_api;
AGES_ASSERT_SIZE(ages_animgraph_api, 8 + 8 * 20);

AGES_END_C

#endif /* AGES_ANIMGRAPH_H */
