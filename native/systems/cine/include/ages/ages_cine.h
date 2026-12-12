/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_cine.h - cinematic sequences: keyed curves, tracks and sections,
 * blending, nested sequences, events, camera cuts, animation and audio cues,
 * and state restore. Public C API of the "cine" system library
 * (docs/systems/cine/DESIGN.md).
 *
 * The library never sees a scene object. It names bindings by index and
 * properties by ages_name_id(); the host looks objects up, applies the outputs,
 * plays animation and audio, switches cameras and dispatches events.
 *
 * Time is an integer tick plus a subframe in [0, 1), at the asset's tick rate.
 * Ranges are [start, end): the end tick is exclusive.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint player index range;
 *   ANY   pure function of its arguments, callable from any thread.
 *
 * Frame:
 *   1. advance()            MAIN   moves time, emits records
 *   2. player_set_initial() MAIN   answers every CAPTURE record
 *   3. evaluate()           RANGE  fills the output arrays
 *   4. the host applies outputs, restores saved values, dispatches events
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_CINE_H
#define AGES_CINE_H

#include "ages/ages_anim_types.h" /* ages_asset_id, ages_asset_header */

AGES_BEGIN_C

#define AGES_CINE_API_MAJOR 1u
#define AGES_CINE_API_MINOR 0u
#define AGES_CINE_STATE_SCHEMA 1u

/* System result codes. */
#define AGES_CINE_ERR_UNLINKED (-100) /* a referenced sub-sequence is not registered */
#define AGES_CINE_ERR_CYCLE    (-101) /* sequences nest in a cycle or deeper than AGES_CINE_MAX_DEPTH */

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_CINE_MAX_ASSETS   4096u
#define AGES_CINE_MAX_PLAYERS  4096u
#define AGES_CINE_MAX_SLOTS    4096u  /* per linked asset */
#define AGES_CINE_MAX_SECTIONS 65536u /* per linked asset, after flattening */
#define AGES_CINE_MAX_DEPTH    16u
#define AGES_CINE_MAX_SAMPLES  8u     /* animation or audio samples per slot */
#define AGES_CINE_MAX_COMPONENTS 9u   /* doubles per slot (a transform) */

#define AGES_ASSET_CINE_SEQUENCE AGES_FOURCC('A','C','S','Q')
#define AGES_CINE_ASSET_VERSION 1u

AGES_DEFINE_HANDLE(ages_cine_player);

/* ---- time --------------------------------------------------------------- */
typedef struct ages_cine_rate { int32_t num; int32_t den; } ages_cine_rate; /* ticks per second = num / den */
typedef struct ages_cine_time { int32_t tick; float subframe; } ages_cine_time;
AGES_ASSERT_SIZE(ages_cine_rate, 8);
AGES_ASSERT_SIZE(ages_cine_time, 8);

/* ---- channels and keys --------------------------------------------------- */
#define AGES_CINE_CHANNEL_CURVE   0 /* double values, tangents (float channels use it too) */
#define AGES_CINE_CHANNEL_STEPPED 1 /* bool, integer, byte, name id: value holds until the next key */
#define AGES_CINE_CHANNEL_EVENT   2 /* keys index the event_keys array, not keys */
#define AGES_CINE_CHANNEL_TRIGGER 3 /* audio trigger: fires once per key crossed; value = clip id */

#define AGES_CINE_CHANNEL_HAS_DEFAULT 1u

#define AGES_CINE_EXTRAP_CONSTANT     0
#define AGES_CINE_EXTRAP_LINEAR       1
#define AGES_CINE_EXTRAP_CYCLE        2
#define AGES_CINE_EXTRAP_CYCLE_OFFSET 3
#define AGES_CINE_EXTRAP_OSCILLATE    4
#define AGES_CINE_EXTRAP_NONE         5 /* no value outside the keys */

/* ages_cine_key.flags: three packed fields. */
#define AGES_CINE_KEY_INTERP_MASK     0x0000000Fu
#define AGES_CINE_INTERP_CONSTANT     0u
#define AGES_CINE_INTERP_LINEAR       1u
#define AGES_CINE_INTERP_CUBIC        2u
#define AGES_CINE_KEY_TANGENT_MASK    0x000000F0u
#define AGES_CINE_TANGENT_USER        0x00u
#define AGES_CINE_TANGENT_BREAK       0x10u
#define AGES_CINE_TANGENT_AUTO        0x20u /* computed at cook */
#define AGES_CINE_TANGENT_SMART_AUTO  0x30u /* computed at cook */
#define AGES_CINE_KEY_WEIGHTED_ARRIVE 0x00000100u
#define AGES_CINE_KEY_WEIGHTED_LEAVE  0x00000200u

/* Tangents are value units per tick. Weights are the handle length in
 * (seconds, value) space, used only when the matching WEIGHTED bit is set. */
typedef struct ages_cine_key {
    int32_t  tick;
    uint32_t flags;
    float    arrive_tangent;
    float    leave_tangent;
    float    arrive_weight;
    float    leave_weight;
    double   value;
} ages_cine_key;
AGES_ASSERT_SIZE(ages_cine_key, 32);

typedef struct ages_cine_event_key {
    int32_t  tick;
    uint32_t event_id; /* ages_name_id of the event name */
    int32_t  payload_int;
    float    payload_float;
} ages_cine_event_key;
AGES_ASSERT_SIZE(ages_cine_event_key, 16);

typedef struct ages_cine_channel_desc {
    int32_t  kind;       /* AGES_CINE_CHANNEL_* */
    uint32_t flags;      /* AGES_CINE_CHANNEL_HAS_DEFAULT */
    int32_t  pre_extrap; /* AGES_CINE_EXTRAP_* (curves only) */
    int32_t  post_extrap;
    double   default_value;
    uint32_t first_key;  /* into keys, or event_keys for EVENT; ticks strictly increasing */
    uint32_t key_count;
} ages_cine_channel_desc;
AGES_ASSERT_SIZE(ages_cine_channel_desc, 32);

/* ---- sections and tracks ------------------------------------------------- */
#define AGES_CINE_BLEND_ABSOLUTE           0
#define AGES_CINE_BLEND_RELATIVE           1
#define AGES_CINE_BLEND_ADDITIVE           2
#define AGES_CINE_BLEND_ADDITIVE_FROM_BASE 3 /* adds value minus the section's value at its start */
#define AGES_CINE_BLEND_OVERRIDE           4

#define AGES_CINE_COMPLETION_KEEP    0
#define AGES_CINE_COMPLETION_RESTORE 1

#define AGES_CINE_SECTION_INACTIVE  1u
#define AGES_CINE_SECTION_NO_START  2u /* unbounded start; start_tick ignored */
#define AGES_CINE_SECTION_NO_END    4u
/* bits 8u and 16u are reserved (pre-roll and post-roll, milestone 2) */
#define AGES_CINE_SECTION_REPEATER  32u /* event sections: fire every evaluated frame in range */

/* Easing curves. "IN" accelerates, "OUT" decelerates. */
#define AGES_CINE_EASE_LINEAR 0
/* Families: add a shape to a family base, e.g. AGES_CINE_EASE_CUBIC + AGES_CINE_EASE_INOUT. */
#define AGES_CINE_EASE_IN    0
#define AGES_CINE_EASE_OUT   1
#define AGES_CINE_EASE_INOUT 2
#define AGES_CINE_EASE_SIN   1
#define AGES_CINE_EASE_QUAD  4
#define AGES_CINE_EASE_CUBIC 7
#define AGES_CINE_EASE_QUART 10
#define AGES_CINE_EASE_QUINT 13
#define AGES_CINE_EASE_EXPO  16
#define AGES_CINE_EASE_CIRC  19
#define AGES_CINE_EASE_COUNT 22

typedef struct ages_cine_section_desc {
    int32_t  start_tick;
    int32_t  end_tick;        /* exclusive */
    int32_t  order;           /* blending order among overlapping sections (override) */
    int32_t  row;             /* editor row; no runtime meaning */
    uint32_t flags;           /* AGES_CINE_SECTION_* */
    int32_t  blend;           /* AGES_CINE_BLEND_* */
    int32_t  completion;      /* AGES_CINE_COMPLETION_* */
    int32_t  ease_in_ticks;
    int32_t  ease_out_ticks;
    int32_t  ease_in_curve;   /* AGES_CINE_EASE_* */
    int32_t  ease_out_curve;
    uint32_t first_channel;   /* into channels; layout per track type below */
    uint32_t channel_count;
    int32_t  weight_channel;  /* index into channels, or -1 */
    int32_t  payload;         /* ANIMATION/AUDIO: clip index; SEQUENCE: sub index; else -1 */
    uint32_t _pad0;
} ages_cine_section_desc;
AGES_ASSERT_SIZE(ages_cine_section_desc, 64);

/* Track types. The comment gives the section channel layout. */
#define AGES_CINE_TRACK_TRANSFORM     0  /* 9 curves: position xyz, rotation xyz (degrees), scale xyz */
#define AGES_CINE_TRACK_FLOAT         1  /* 1 curve */
#define AGES_CINE_TRACK_DOUBLE        2  /* 1 curve */
#define AGES_CINE_TRACK_VECTOR        3  /* 2..4 curves */
#define AGES_CINE_TRACK_COLOR         4  /* 4 curves: r g b a */
#define AGES_CINE_TRACK_BOOL          5  /* 1 stepped */
#define AGES_CINE_TRACK_INTEGER       6  /* 1 stepped */
#define AGES_CINE_TRACK_BYTE          7  /* 1 stepped */
#define AGES_CINE_TRACK_NAME          8  /* 1 stepped: string or object reference as a name id */
#define AGES_CINE_TRACK_VISIBILITY    9  /* 1 stepped */
#define AGES_CINE_TRACK_ACTIVATION    10 /* no channels: binding is spawned and active inside a section */
#define AGES_CINE_TRACK_ANIMATION     11 /* no channels; payload = clip */
#define AGES_CINE_TRACK_AUDIO         12 /* optional 2 curves: volume, rate; payload = clip */
#define AGES_CINE_TRACK_AUDIO_TRIGGER 13 /* 1 trigger */
#define AGES_CINE_TRACK_CAMERA_CUT    14 /* no channels; payload = the camera's binding index */
#define AGES_CINE_TRACK_EVENT         15 /* 1 event */
#define AGES_CINE_TRACK_FADE          16 /* 1 curve in [0, 1] */
#define AGES_CINE_TRACK_TIME_DILATION 17 /* 1 curve, applied to the player's rate */
#define AGES_CINE_TRACK_SEQUENCE      18 /* payload = sub index */
#define AGES_CINE_TRACK_COUNT         19

#define AGES_CINE_TRACK_MUTED          1u
#define AGES_CINE_TRACK_EXCLUSIVE_ROWS 2u /* only the highest-order section in range plays (shots) */
#define AGES_CINE_TRACK_ADDITIVE_LAYER 4u /* animation: this layer adds on top */

/* For CAMERA_CUT sections, `payload` is the binding index of the camera. */
typedef struct ages_cine_track_desc {
    int32_t  type;          /* AGES_CINE_TRACK_* */
    uint32_t flags;         /* AGES_CINE_TRACK_* flag bits */
    int32_t  binding;       /* into bindings, or -1 for master tracks */
    uint32_t property_id;   /* ages_name_id; 0 = the track type's default: "transform", "visibility",
                             * "activation", "fade", "time_dilation"; animation and camera cut keep 0 */
    uint32_t first_section;
    uint32_t section_count;
    int32_t  order;         /* animation layer order; higher blends later */
    uint32_t layer_mask_id; /* animation: host-defined body mask, 0 = whole body */
} ages_cine_track_desc;
AGES_ASSERT_SIZE(ages_cine_track_desc, 32);

#define AGES_CINE_BINDING_SPAWNABLE 1u /* the host creates it on SPAWN and destroys it on DESPAWN */

typedef struct ages_cine_binding_desc {
    uint32_t name_id; /* ages_name_id of the binding name */
    uint32_t flags;   /* AGES_CINE_BINDING_* */
    int32_t  parent;  /* parent binding (e.g. component of an object), or -1 */
    uint32_t _pad0;
} ages_cine_binding_desc;
AGES_ASSERT_SIZE(ages_cine_binding_desc, 16);

#define AGES_CINE_CLIP_REVERSE 1u
#define AGES_CINE_CLIP_LOOP    2u

typedef struct ages_cine_clip_desc {
    uint32_t clip_id;          /* host-chosen; returned in samples */
    uint32_t slot_id;          /* ages_name_id of the animation slot or audio bus */
    uint32_t flags;            /* AGES_CINE_CLIP_* */
    int32_t  start_offset_ticks;
    int32_t  end_offset_ticks;
    int32_t  first_loop_offset_ticks;
    float    play_rate;        /* > 0 */
    float    duration_seconds; /* clip length; > 0 */
} ages_cine_clip_desc;
AGES_ASSERT_SIZE(ages_cine_clip_desc, 32);

#define AGES_CINE_SUB_LOOP 1u

typedef struct ages_cine_sub_desc {
    uint64_t content_hash;            /* of the sub-sequence blob */
    int32_t  start_offset_ticks;      /* in inner ticks */
    int32_t  first_loop_offset_ticks;
    float    play_rate;               /* inner seconds per outer second; > 0 */
    uint32_t flags;                   /* AGES_CINE_SUB_* */
    int32_t  bias;                    /* added to the hierarchical bias of the inner level */
    uint32_t first_override;
    uint32_t override_count;
    int32_t  end_offset_ticks;        /* inner ticks cut from the end of the playback range */
} ages_cine_sub_desc;
AGES_ASSERT_SIZE(ages_cine_sub_desc, 40);

typedef struct ages_cine_override_desc {
    int32_t inner_binding;
    int32_t outer_binding;
} ages_cine_override_desc;
AGES_ASSERT_SIZE(ages_cine_override_desc, 8);

/* Everything a cook needs. Each view's stride is the element size. */
typedef struct ages_cine_sequence_desc {
    uint32_t size; uint32_t version; /* version 1 */
    ages_cine_rate tick_rate;        /* default 24000/1 */
    ages_cine_rate display_rate;     /* for editors, e.g. 30/1 */
    int32_t start_tick;              /* playback range */
    int32_t end_tick;                /* exclusive */
    ages_cview bindings;             /* ages_cine_binding_desc */
    ages_cview tracks;               /* ages_cine_track_desc */
    ages_cview sections;             /* ages_cine_section_desc */
    ages_cview channels;             /* ages_cine_channel_desc */
    ages_cview keys;                 /* ages_cine_key */
    ages_cview event_keys;           /* ages_cine_event_key */
    ages_cview clips;                /* ages_cine_clip_desc */
    ages_cview subs;                 /* ages_cine_sub_desc */
    ages_cview overrides;            /* ages_cine_override_desc */
} ages_cine_sequence_desc;
AGES_ASSERT_SIZE(ages_cine_sequence_desc, 248);

/* ---- linked asset: info and output slots -------------------------------- */
typedef struct ages_cine_asset_info {
    uint32_t size; uint32_t version; /* version 1 */
    uint64_t content_hash;
    ages_cine_rate tick_rate;
    ages_cine_rate display_rate;
    int32_t  start_tick;
    int32_t  end_tick;
    uint32_t slot_count;
    uint32_t value_count;   /* doubles a player needs */
    uint32_t sample_count;  /* ages_cine_sample entries a player needs */
    uint32_t section_count; /* after flattening */
    uint32_t binding_count; /* root bindings plus unbound inner ones */
    uint32_t linked;        /* 0 = a sub-sequence is missing; counts are 0 */
} ages_cine_asset_info;
AGES_ASSERT_SIZE(ages_cine_asset_info, 64);

#define AGES_CINE_SLOT_VALUE      0 /* doubles */
#define AGES_CINE_SLOT_ANIMATION  1 /* samples */
#define AGES_CINE_SLOT_AUDIO      2 /* samples */
#define AGES_CINE_SLOT_CAMERA_CUT 3 /* samples; clip_id = camera binding index */

/* A slot is one (binding, property) pair or one master channel. The table is
 * fixed for a linked asset. */
typedef struct ages_cine_slot_desc {
    int32_t  binding;         /* -1 for master slots */
    uint32_t property_id;
    int32_t  kind;            /* AGES_CINE_SLOT_* */
    int32_t  track_type;      /* AGES_CINE_TRACK_* */
    uint32_t component_count; /* VALUE slots */
    uint32_t value_offset;    /* into the player's values */
    int32_t  sample_offset;   /* into the player's samples, or -1 */
    uint32_t flags;           /* reserved, 0 */
} ages_cine_slot_desc;
AGES_ASSERT_SIZE(ages_cine_slot_desc, 32);

/* ---- players ------------------------------------------------------------- */
#define AGES_CINE_FINISH_RESTORE 0 /* when playback ends, restore sections that ask for it */
#define AGES_CINE_FINISH_HOLD    1 /* stay on the last frame, keep state */

typedef struct ages_cine_player_desc {
    uint32_t size; uint32_t version; /* version 1 */
    ages_asset_id asset;
    uint32_t flags;                  /* AGES_CINE_PLAYER_* */
    int32_t  finish;                 /* AGES_CINE_FINISH_* */
    uint64_t user_data;              /* returned by player_info */
} ages_cine_player_desc;
AGES_ASSERT_SIZE(ages_cine_player_desc, 32);

#define AGES_CINE_PLAYER_EVENTS_ON_SCRUB 1u

#define AGES_CINE_LOOP_NONE     0
#define AGES_CINE_LOOP_REPEAT   1
#define AGES_CINE_LOOP_PINGPONG 2

typedef struct ages_cine_play_params {
    uint32_t size; uint32_t version; /* version 1 */
    float    rate;       /* negative plays backwards; 0 holds */
    int32_t  loop_mode;  /* AGES_CINE_LOOP_* */
    int32_t  loop_count; /* extra passes; -1 = forever */
    uint32_t flags;      /* reserved, 0 */
} ages_cine_play_params;
AGES_ASSERT_SIZE(ages_cine_play_params, 24);

#define AGES_CINE_SET_JUMP  0 /* no events between the old and new time */
#define AGES_CINE_SET_SCRUB 1 /* events only with AGES_CINE_PLAYER_EVENTS_ON_SCRUB */

#define AGES_CINE_STATUS_STOPPED 0
#define AGES_CINE_STATUS_PLAYING 1
#define AGES_CINE_STATUS_PAUSED  2

typedef struct ages_cine_player_info {
    uint32_t size; uint32_t version; /* version 1 */
    ages_asset_id asset;
    ages_cine_time time;
    float    rate;
    int32_t  status;          /* AGES_CINE_STATUS_* */
    int32_t  loop_mode;
    int32_t  loop_index;
    uint32_t active_sections;
    uint32_t flags;
} ages_cine_player_info;
AGES_ASSERT_SIZE(ages_cine_player_info, 48);

typedef struct ages_cine_section_state { /* debugger */
    uint32_t section;     /* flattened index */
    int32_t  slot;        /* -1 for sequence sections */
    int32_t  depth;
    int32_t  bias;
    int32_t  local_tick;
    float    ease_weight;
    float    weight;      /* ease x weight channel */
    uint32_t flags;
} ages_cine_section_state;
AGES_ASSERT_SIZE(ages_cine_section_state, 32);

/* ---- lifecycle records --------------------------------------------------- */
#define AGES_CINE_RECORD_CAPTURE  1 /* slot became active: send its current value */
#define AGES_CINE_RECORD_RESTORE  2 /* slot ended with restore: write the saved value back */
#define AGES_CINE_RECORD_RELEASE  3 /* slot ended with keep: drop the saved value */
#define AGES_CINE_RECORD_EVENT    4 /* id = event id, payload set */
#define AGES_CINE_RECORD_TRIGGER  5 /* audio trigger: id = clip id */
#define AGES_CINE_RECORD_SPAWN    6 /* binding set */
#define AGES_CINE_RECORD_DESPAWN  7
#define AGES_CINE_RECORD_LOOPED   8
#define AGES_CINE_RECORD_FINISHED 9

/* Order within one advance, per player: SPAWN, CAPTURE, EVENT/TRIGGER/LOOPED in
 * play-direction time order, RESTORE/RELEASE, DESPAWN, FINISHED. */
typedef struct ages_cine_record {
    ages_cine_player player;
    int32_t  type;    /* AGES_CINE_RECORD_* */
    int32_t  slot;    /* or -1 */
    int32_t  binding; /* or -1 */
    uint32_t id;
    int32_t  tick;    /* root ticks */
    int32_t  payload_int;
    float    payload_float;
    uint32_t flags;   /* reserved, 0 */
} ages_cine_record;
AGES_ASSERT_SIZE(ages_cine_record, 40);

/* ---- evaluation ---------------------------------------------------------- */
typedef struct ages_cine_sample {
    uint32_t clip_id;       /* camera cut slots: camera binding index */
    uint32_t slot_id;       /* animation slot or audio bus */
    uint32_t layer_mask_id;
    uint32_t flags;         /* AGES_CINE_SAMPLE_* */
    float    time_seconds;  /* position inside the clip */
    float    weight;        /* audio: volume */
    float    rate;
    int32_t  order;         /* animation layer order */
} ages_cine_sample;
AGES_ASSERT_SIZE(ages_cine_sample, 32);

#define AGES_CINE_SAMPLE_ADDITIVE 1u

#define AGES_CINE_OUT_WRITTEN 1u /* the slot has a value this frame */
#define AGES_CINE_OUT_ACTIVE  2u

/* Host-owned output arrays for `count` players. For player i:
 *   values [value_base[i]  .. + asset value_count)
 *   samples[sample_base[i] .. + asset sample_count)
 *   slot_flags / sample_counts [slot_base[i] .. + asset slot_count)
 * A player whose ranges would pass a capacity is skipped (AGES_ERR_BUFFER_TOO_SMALL).
 * The host must prefill nothing: evaluate writes every flag and count. */
typedef struct ages_cine_eval_batch {
    uint32_t size; uint32_t version; /* version 1 */
    const ages_cine_player* players;
    const uint32_t* value_base;
    const uint32_t* sample_base;
    const uint32_t* slot_base;
    double*           values;
    ages_cine_sample* samples;
    uint32_t*         sample_counts;
    uint32_t*         slot_flags;     /* AGES_CINE_OUT_* */
    uint32_t count;
    uint32_t value_capacity;
    uint32_t sample_capacity;
    uint32_t slot_capacity;
} ages_cine_eval_batch;
AGES_ASSERT_SIZE(ages_cine_eval_batch, 88);

/* ---- function table ------------------------------------------------------ */
typedef struct ages_cine_api {
    uint32_t size; uint32_t version; /* sizeof(ages_cine_api), AGES_CINE_API_MINOR */

    /* ANY: validate and write the asset blob. With out == null or capacity too
     * small, sets out_size and returns AGES_ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *sequence_cook)(ages_plugin_ctx* ctx, const ages_cine_sequence_desc* desc,
                                           void* out, uint64_t capacity, uint64_t* out_size);
    /* MAIN: the blob is copied and fully validated. `id` is host-chosen, nonzero. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size);
    /* MAIN: AGES_ERR_STATE while a player or a linked parent uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, ages_asset_id id);
    /* MAIN: links on demand (resolves sub-sequences by content hash). */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_asset_info* out_info);
    /* MAIN */
    ages_result (AGES_CALL *asset_slots)(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_slot_desc* out,
                                         uint32_t capacity, uint32_t* out_count);

    /* MAIN: the linked binding list: the asset's own bindings first, then inner
     * bindings no override mapped. Every binding index in slots, records and
     * camera cut samples refers to this list. */
    ages_result (AGES_CALL *asset_bindings)(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_binding_desc* out,
                                            uint32_t capacity, uint32_t* out_count);

    /* MAIN: links the asset; AGES_CINE_ERR_UNLINKED or AGES_CINE_ERR_CYCLE if it cannot. */
    ages_result (AGES_CALL *player_create)(ages_plugin_ctx* ctx, const ages_cine_player_desc* desc,
                                           ages_cine_player* out_player);
    /* MAIN: the host restores its saved values itself. */
    ages_result (AGES_CALL *player_destroy)(ages_plugin_ctx* ctx, ages_cine_player player);
    /* MAIN: from the current time; from the start (or end, backwards) if stopped. */
    ages_result (AGES_CALL *player_play)(ages_plugin_ctx* ctx, ages_cine_player player, const ages_cine_play_params* params);
    /* MAIN */
    ages_result (AGES_CALL *player_pause)(ages_plugin_ctx* ctx, ages_cine_player player);
    /* MAIN: the next advance emits RESTORE records. */
    ages_result (AGES_CALL *player_stop)(ages_plugin_ctx* ctx, ages_cine_player player);
    /* MAIN: mode is AGES_CINE_SET_*; works while paused or stopped (editor preview). */
    ages_result (AGES_CALL *player_set_time)(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_time time,
                                             int32_t mode);
    /* MAIN: answer a CAPTURE. count = the slot's component_count. A slot never
     * answered uses the channel default, else 0. */
    ages_result (AGES_CALL *player_set_initial)(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot,
                                                const double* values, uint32_t count);

    /* READ: the stored initial values of an active slot, so a host that lost its
     * saved originals (a script reload) can recover them. AGES_ERR_NOT_FOUND when
     * the slot has none; count = capacity, at least the slot's component_count. */
    ages_result (AGES_CALL *player_get_initial)(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot,
                                                double* out_values, uint32_t count);

    /* MAIN: advance every player by dt_seconds (>= 0; direction comes from rate).
     * Stopped or paused players still emit records for a pending set_time or stop.
     * If `capacity` is too small nothing changes: out_count holds the need and the
     * result is AGES_ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *advance)(ages_plugin_ctx* ctx, double dt_seconds, ages_cine_record* out,
                                     uint32_t capacity, uint32_t* out_count);
    /* RANGE: players [begin, end) of the batch. */
    ages_result (AGES_CALL *evaluate)(ages_plugin_ctx* ctx, const ages_cine_eval_batch* batch,
                                      uint32_t begin, uint32_t end);

    /* READ */
    ages_result (AGES_CALL *player_info)(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_player_info* out_info);
    /* READ: active sections, for the debugger. */
    ages_result (AGES_CALL *player_sections)(ages_plugin_ctx* ctx, ages_cine_player player,
                                             ages_cine_section_state* out, uint32_t capacity, uint32_t* out_count);

    /* ANY: editor helpers, same maths as playback. `channel->first_key` indexes `keys`. */
    ages_result (AGES_CALL *curve_evaluate)(ages_plugin_ctx* ctx, const ages_cine_channel_desc* channel,
                                            const ages_cine_key* keys, ages_cine_rate tick_rate,
                                            const ages_cine_time* times, double* out_values, uint32_t count);
    /* ANY: fill tangents of AUTO, SMART_AUTO and linear keys in place. */
    ages_result (AGES_CALL *curve_auto_tangents)(ages_plugin_ctx* ctx, ages_cine_key* keys, uint32_t count,
                                                 ages_cine_rate tick_rate);
} ages_cine_api;
AGES_ASSERT_SIZE(ages_cine_api, 168);

AGES_END_C

#endif /* AGES_CINE_H */
