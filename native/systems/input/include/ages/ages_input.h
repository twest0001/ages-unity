/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_input.h - input mapping: actions, prioritised mapping contexts,
 * modifiers, triggers, chords, input modes, key remapping. Public C API of the
 * "input" system library. Design: docs/systems/input/DESIGN.md.
 *
 * Engine-neutral. The library never reads a device: the host registers keys,
 * submits key events and reads action events back. Time is in real (undilated)
 * seconds, angles are radians.
 *
 * Frame: player_submit / inject (any number of times), then update(dt), then
 * events and the other READ calls until the next MAIN call. Context changes are
 * applied at the start of the next update.
 *
 * Threading (docs/ARCHITECTURE.md section 4): MAIN unless a function says READ.
 * There are no RANGE entry points.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Batch functions apply every valid entry, skip the others, and return the
 * first error. Blobs are untrusted and fully validated.
 */
#ifndef AGES_INPUT_H
#define AGES_INPUT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_INPUT_API_MAJOR 1u
#define AGES_INPUT_API_MINOR 0u
#define AGES_INPUT_STATE_SCHEMA 1u

/* Limits (also answered by desc->query as "max_players" and so on). */
#define AGES_INPUT_MAX_PLAYERS 64u
#define AGES_INPUT_MAX_KEYS 4096u
#define AGES_INPUT_MAX_ACTIONS 1024u
#define AGES_INPUT_MAX_CONTEXTS 1024u            /* registered */
#define AGES_INPUT_MAX_CONTEXTS_PER_PLAYER 32u   /* applied */
#define AGES_INPUT_MAX_MAPPINGS_PER_PLAYER 1024u /* resolved */
#define AGES_INPUT_MAX_MODIFIERS 16u             /* per chain */
#define AGES_INPUT_MAX_TRIGGERS 16u              /* per chain, library-added ones excluded */
#define AGES_INPUT_MAX_CURVE_FLOATS 4096u        /* per blob */
#define AGES_INPUT_MAX_MODE_TAGS 64u
#define AGES_INPUT_MAX_REMAPS 1024u              /* per player */
#define AGES_INPUT_MAX_QUERY_BYTES 65536u        /* mode query blob */

#define AGES_INPUT_NONE 0u                       /* no key, no action, no mappable name */
#define AGES_INPUT_KEY_ANY 0xFFFFFFFFu           /* a mapping that takes whichever key is pressed */

AGES_DEFINE_HANDLE(ages_input_player);

/* ---- values --------------------------------------------------------------- */
/* Increasing size: combining two values takes the larger type. */
#define AGES_INPUT_VALUE_BOOL  0
#define AGES_INPUT_VALUE_AXIS1 1
#define AGES_INPUT_VALUE_AXIS2 2
#define AGES_INPUT_VALUE_AXIS3 3

/* How several keys mapped to one action combine, per component. */
#define AGES_INPUT_ACCUMULATE_HIGHEST 0          /* largest absolute value wins */
#define AGES_INPUT_ACCUMULATE_SUM     1

/* ---- keys ----------------------------------------------------------------- */
/* A key id is ages_name_id of a host path such as "keyboard/w". */
#define AGES_INPUT_KEY_ANALOG      1u            /* any non-zero value counts as down */
#define AGES_INPUT_KEY_BUTTON_AXIS 2u            /* digital key that behaves as analog */
#define AGES_INPUT_KEY_GAMEPAD     4u
#define AGES_INPUT_KEY_TOUCH       8u
#define AGES_INPUT_KEY_GESTURE     16u
#define AGES_INPUT_KEY_DELTA       32u           /* VALUE events add up; cleared after update */
#define AGES_INPUT_KEY_NOT_ANY     64u           /* never matched by AGES_INPUT_KEY_ANY */

typedef struct ages_input_key_desc {
    uint32_t id;
    int32_t  value_type;                         /* AGES_INPUT_VALUE_* */
    uint32_t flags;                              /* AGES_INPUT_KEY_* */
    uint32_t virtual_of;                         /* nonzero: read that key's state instead */
} ages_input_key_desc;
AGES_ASSERT_SIZE(ages_input_key_desc, 16);

#define AGES_INPUT_EVENT_PRESS   0u              /* value[0] = pressure, 1 for a plain button */
#define AGES_INPUT_EVENT_RELEASE 1u
#define AGES_INPUT_EVENT_VALUE   2u              /* new axis value, or a delta to add */

typedef struct ages_input_key_event {
    uint32_t key_id;
    uint32_t kind;                               /* AGES_INPUT_EVENT_* */
    float    value[3];
    uint32_t _pad0;
} ages_input_key_event;
AGES_ASSERT_SIZE(ages_input_key_event, 24);

/* ---- modifiers ------------------------------------------------------------ */
#define AGES_INPUT_MOD_DEADZONE     1            /* mode AGES_INPUT_DEADZONE_*; p0 lower, p1 upper (0.2, 1) */
#define AGES_INPUT_MOD_SCALAR       2            /* p = per-axis scale (1,1,1) */
#define AGES_INPUT_MOD_SCALE_BY_DT  3
#define AGES_INPUT_MOD_NEGATE       4            /* flags AGES_INPUT_NEGATE_* (all three) */
#define AGES_INPUT_MOD_SMOOTH       5
#define AGES_INPUT_MOD_SMOOTH_DELTA 6            /* mode AGES_INPUT_SMOOTH_*; p0 speed (0.5), p1 easing exponent (2) */
#define AGES_INPUT_MOD_CURVE_EXP    7            /* p = per-axis exponent (1,1,1) */
#define AGES_INPUT_MOD_CURVE_USER   8            /* curve_first / curve_count */
#define AGES_INPUT_MOD_FOV_SCALE    9            /* mode AGES_INPUT_FOV_*; p0 scale (1) */
#define AGES_INPUT_MOD_TO_WORLD     10           /* device axes to host space (DESIGN section 9) */
#define AGES_INPUT_MOD_SWIZZLE      11           /* mode AGES_INPUT_SWIZZLE_* */

#define AGES_INPUT_DEADZONE_AXIAL           0
#define AGES_INPUT_DEADZONE_RADIAL          1    /* the default */
#define AGES_INPUT_DEADZONE_UNSCALED_RADIAL 2

#define AGES_INPUT_NEGATE_X 1u
#define AGES_INPUT_NEGATE_Y 2u
#define AGES_INPUT_NEGATE_Z 4u

#define AGES_INPUT_SWIZZLE_YXZ 0                 /* the default */
#define AGES_INPUT_SWIZZLE_ZYX 1
#define AGES_INPUT_SWIZZLE_XZY 2
#define AGES_INPUT_SWIZZLE_YZX 3
#define AGES_INPUT_SWIZZLE_ZXY 4

#define AGES_INPUT_SMOOTH_LERP                1  /* the default */
#define AGES_INPUT_SMOOTH_INTERP_TO           2
#define AGES_INPUT_SMOOTH_INTERP_CONSTANT_TO  3
#define AGES_INPUT_SMOOTH_CIRCULAR_IN         4
#define AGES_INPUT_SMOOTH_CIRCULAR_OUT        5
#define AGES_INPUT_SMOOTH_CIRCULAR_IN_OUT     6
#define AGES_INPUT_SMOOTH_EASE_IN             7
#define AGES_INPUT_SMOOTH_EASE_OUT            8
#define AGES_INPUT_SMOOTH_EASE_IN_OUT         9
#define AGES_INPUT_SMOOTH_EXPO_IN             10
#define AGES_INPUT_SMOOTH_EXPO_OUT            11
#define AGES_INPUT_SMOOTH_EXPO_IN_OUT         12
#define AGES_INPUT_SMOOTH_SIN_IN              13
#define AGES_INPUT_SMOOTH_SIN_OUT             14
#define AGES_INPUT_SMOOTH_SIN_IN_OUT          15

#define AGES_INPUT_FOV_STANDARD 0                /* tan(fov/2) / tan(40 degrees) */
#define AGES_INPUT_FOV_ANGLE    1                /* multiplies by the angle in degrees (old behaviour) */

typedef struct ages_input_modifier_def {
    int32_t  type;                               /* AGES_INPUT_MOD_* */
    uint32_t flags;
    int32_t  mode;
    uint32_t curve_first;                        /* index into the blob's float array */
    uint32_t curve_count[3];                     /* (x,y) points for axis x, y, z; consecutive; x ascending */
    float    p[3];
} ages_input_modifier_def;
AGES_ASSERT_SIZE(ages_input_modifier_def, 40);

/* ---- triggers ------------------------------------------------------------- */
#define AGES_INPUT_TRIG_DOWN             1
#define AGES_INPUT_TRIG_PRESSED          2
#define AGES_INPUT_TRIG_RELEASED         3
#define AGES_INPUT_TRIG_HOLD             4       /* p0 hold seconds (1); flag ONE_SHOT */
#define AGES_INPUT_TRIG_HOLD_AND_RELEASE 5       /* p0 hold seconds (0.5) */
#define AGES_INPUT_TRIG_TAP              6       /* p0 release-within seconds (0.2) */
#define AGES_INPUT_TRIG_REPEATED_TAP     7       /* p0 release-within (0.2), p1 repeat delay (0.5), i0 taps (2) */
#define AGES_INPUT_TRIG_PULSE            8       /* p0 interval (1); i0 limit, 0 = none; flag ON_START (set) */
#define AGES_INPUT_TRIG_CHORD            9       /* action_id = the chording action */
#define AGES_INPUT_TRIG_CHORD_BLOCKER    10      /* added by the library; rejected in blobs */

#define AGES_INPUT_TRIG_ONE_SHOT      1u
#define AGES_INPUT_TRIG_ON_START      2u
#define AGES_INPUT_TRIG_TIME_DILATION 4u         /* held time scales with the player's time_dilation */

#define AGES_INPUT_DEFAULT_ACTUATION 0.5f

typedef struct ages_input_trigger_def {
    int32_t  type;                               /* AGES_INPUT_TRIG_* */
    uint32_t flags;
    float    actuation;                          /* magnitude at which the key counts */
    float    p0;
    float    p1;
    int32_t  i0;
    uint32_t action_id;
    uint32_t _pad0;
} ages_input_trigger_def;
AGES_ASSERT_SIZE(ages_input_trigger_def, 32);

/* ---- action blob ---------------------------------------------------------- *
 * Little-endian, 4-byte aligned, no gaps:
 *   ages_input_action_header,
 *   ages_input_modifier_def[modifier_count],
 *   ages_input_trigger_def[trigger_count],
 *   float[curve_float_count].
 * total_size is exactly that sum. */
#define AGES_INPUT_ACTION_MAGIC AGES_FOURCC('A', 'I', 'A', 'C')
#define AGES_INPUT_ASSET_VERSION 1u

#define AGES_INPUT_ACTION_TRIGGER_WHEN_PAUSED 1u
#define AGES_INPUT_ACTION_CONSUME_INPUT       2u /* hides its keys from lower-priority contexts */
#define AGES_INPUT_ACTION_RESERVE_ALL         4u /* its keys can never be remapped over */

typedef struct ages_input_action_header {
    uint32_t magic;
    uint32_t version;
    uint32_t total_size;
    int32_t  value_type;
    int32_t  accumulation;
    uint32_t flags;                              /* AGES_INPUT_ACTION_* */
    uint32_t modifier_count;
    uint32_t trigger_count;
    uint32_t curve_float_count;
    uint32_t _pad0;
} ages_input_action_header;
AGES_ASSERT_SIZE(ages_input_action_header, 40);

/* ---- context blob --------------------------------------------------------- *
 * Little-endian, 4-byte aligned, no gaps:
 *   ages_input_context_header,
 *   ages_input_profile_def[profile_count],        profiles[0].profile_id == 0 (the default)
 *   ages_input_mapping_def[mapping_count],
 *   ages_input_modifier_def[modifier_count],
 *   ages_input_trigger_def[trigger_count],
 *   float[curve_float_count],
 *   uint8_t[query_size] padded with zeros to a multiple of 4: a compiled tag
 *   query of the "tags" system, or nothing (matches every mode).
 * Every action_id must already be registered. */
#define AGES_INPUT_CONTEXT_MAGIC AGES_FOURCC('A', 'I', 'C', 'X')

#define AGES_INPUT_CONTEXT_COUNT_REGISTRATIONS 1u /* added N times, removed on the Nth remove */
#define AGES_INPUT_CONTEXT_FILTER_BY_MODE      2u /* skipped unless the query matches the player's mode */

typedef struct ages_input_context_header {
    uint32_t magic;
    uint32_t version;
    uint32_t total_size;
    uint32_t flags;                              /* AGES_INPUT_CONTEXT_* */
    uint32_t profile_count;                      /* >= 1 */
    uint32_t mapping_count;
    uint32_t modifier_count;
    uint32_t trigger_count;
    uint32_t curve_float_count;
    uint32_t query_size;
} ages_input_context_header;
AGES_ASSERT_SIZE(ages_input_context_header, 40);

/* Mappings used while the player's key profile is profile_id; a context with no
 * entry for the active profile uses profile 0. */
typedef struct ages_input_profile_def {
    uint32_t profile_id;
    uint32_t first_mapping;
    uint32_t mapping_count;
    uint32_t _pad0;
} ages_input_profile_def;
AGES_ASSERT_SIZE(ages_input_profile_def, 16);

typedef struct ages_input_mapping_def {
    uint32_t action_id;
    uint32_t key_id;                             /* AGES_INPUT_NONE: unbound by default */
    uint32_t name_id;                            /* mappable name, or AGES_INPUT_NONE: not remappable */
    uint32_t first_modifier;
    uint32_t modifier_count;
    uint32_t first_trigger;
    uint32_t trigger_count;
    uint32_t flags;                              /* 0 */
} ages_input_mapping_def;
AGES_ASSERT_SIZE(ages_input_mapping_def, 32);

/* ---- players -------------------------------------------------------------- */
#define AGES_INPUT_ADD_KEEP_HELD_KEYS 1u /* default: a newly mapped BOOL action ignores a key
                                          * already held until it is released */
#define AGES_INPUT_ADD_FLUSH          2u /* forget all action state at the rebuild */

#define AGES_INPUT_PLAYER_PAUSED 1u

typedef struct ages_input_player_params {
    uint32_t size; uint32_t version;             /* AGES_INPUT_PLAYER_PARAMS_VERSION */
    float    fov;                                /* radians; for FOV scaling. Default 80 degrees */
    float    time_dilation;                      /* default 1 */
    uint32_t flags;                              /* AGES_INPUT_PLAYER_* */
    uint32_t _pad0;
} ages_input_player_params;
#define AGES_INPUT_PLAYER_PARAMS_VERSION 1u
AGES_ASSERT_SIZE(ages_input_player_params, 24);

typedef struct ages_input_injection {
    uint32_t action_id;
    float    value[3];                           /* clipped to the action's value type */
} ages_input_injection;
AGES_ASSERT_SIZE(ages_input_injection, 16);

/* ---- results -------------------------------------------------------------- */
#define AGES_INPUT_STATE_NONE      0u
#define AGES_INPUT_STATE_ONGOING   1u
#define AGES_INPUT_STATE_TRIGGERED 2u

/* Event bits. One update sets one bit, except a trigger that goes from none to
 * triggered in one step: STARTED | TRIGGERED (dispatch STARTED first). */
#define AGES_INPUT_TRIGGERED 1u
#define AGES_INPUT_STARTED   2u
#define AGES_INPUT_ONGOING   4u
#define AGES_INPUT_CANCELED  8u
#define AGES_INPUT_COMPLETED 16u

/* Ordered by player id, then by the first mapping of the action. */
typedef struct ages_input_event {
    ages_input_player player;
    uint32_t action_id;
    uint32_t events;                             /* AGES_INPUT_TRIGGERED..., never 0 */
    float    value[3];
    int32_t  value_type;
    float    elapsed;                            /* seconds ongoing or triggered */
    float    triggered;                          /* seconds triggered */
} ages_input_event;
AGES_ASSERT_SIZE(ages_input_event, 40);

typedef struct ages_input_action_state {
    uint32_t action_id;
    int32_t  value_type;
    uint32_t events;                             /* from the last update, may be 0 */
    uint32_t trigger_state;                      /* AGES_INPUT_STATE_* */
    float    value[3];
    float    elapsed;
    float    triggered;
    uint32_t _pad0;
} ages_input_action_state;
AGES_ASSERT_SIZE(ages_input_action_state, 40);

/* One resolved mapping, in evaluation order (debuggers, glyphs). */
typedef struct ages_input_mapping_info {
    uint32_t context_id;
    uint32_t action_id;
    uint32_t key_id;                             /* after remapping */
    uint32_t name_id;
    int32_t  priority;
    uint32_t trigger_count;                      /* chord blockers included */
    uint32_t modifier_count;
    uint32_t flags;                              /* AGES_INPUT_MAPPING_* */
} ages_input_mapping_info;
#define AGES_INPUT_MAPPING_REMAPPED 1u
#define AGES_INPUT_MAPPING_CHORDED  2u
#define AGES_INPUT_MAPPING_BLOCKABLE 4u          /* carries a chord blocker */
AGES_ASSERT_SIZE(ages_input_mapping_info, 32);

/* ---- remapping ------------------------------------------------------------ */
/* Each default mapping with a mappable name owns one slot: its position, from 0,
 * among the context's mappings with the same name and device class (the
 * GAMEPAD, TOUCH and GESTURE bits of its key; unbound keys are class 0). An
 * override replaces that slot's key and keeps its modifiers and triggers. A
 * slot past the defaults adds a key that uses slot 0's chains. key_id
 * AGES_INPUT_NONE unbinds the slot. */
typedef struct ages_input_remap {
    uint32_t profile_id;                         /* 0 = default profile */
    uint32_t name_id;
    int32_t  slot;
    uint32_t device_class;                       /* AGES_INPUT_KEY_GAMEPAD | TOUCH | GESTURE bits */
    uint32_t key_id;                             /* of that class, or AGES_INPUT_NONE */
} ages_input_remap;
AGES_ASSERT_SIZE(ages_input_remap, 20);

#define AGES_INPUT_ISSUE_RESERVED       1u       /* an action with RESERVE_ALL has the key */
#define AGES_INPUT_ISSUE_HIDES          2u       /* a lower-priority mapping would be hidden */
#define AGES_INPUT_ISSUE_HIDDEN         4u       /* a higher-priority mapping hides this one */
#define AGES_INPUT_ISSUE_SAME_CONTEXT   8u
#define AGES_INPUT_ISSUE_TYPE_PROMOTION 16u
#define AGES_INPUT_ISSUE_TYPE_DEMOTION  32u
#define AGES_INPUT_ISSUE_ALL            63u      /* the usual blocking mask */

typedef struct ages_input_issue {
    uint32_t issue;                              /* one AGES_INPUT_ISSUE_* bit */
    uint32_t context_id;                         /* 0 for the type issues */
    uint32_t action_id;
    uint32_t _pad0;
} ages_input_issue;
AGES_ASSERT_SIZE(ages_input_issue, 16);

/* ---- function table ------------------------------------------------------- *
 * List functions write up to `capacity` items and put the total in out_count;
 * they return AGES_ERR_BUFFER_TOO_SMALL when it did not fit. */
typedef struct ages_input_api {
    uint32_t size; uint32_t version;             /* version = AGES_INPUT_API_MINOR */

    /* MAIN. Add or replace keys. */
    ages_result (AGES_CALL *keys_register)(ages_plugin_ctx* ctx, const ages_input_key_desc* keys, uint32_t count);
    /* MAIN. The blob is copied. Replacing an id rebuilds the players using it. */
    ages_result (AGES_CALL *action_register)(ages_plugin_ctx* ctx, uint32_t action_id, const void* blob, uint64_t size);
    /* MAIN. AGES_ERR_STATE while a registered context refers to it. */
    ages_result (AGES_CALL *action_unregister)(ages_plugin_ctx* ctx, uint32_t action_id);
    ages_result (AGES_CALL *context_register)(ages_plugin_ctx* ctx, uint32_t context_id, const void* blob, uint64_t size);
    /* MAIN. Also removes it from every player. */
    ages_result (AGES_CALL *context_unregister)(ages_plugin_ctx* ctx, uint32_t context_id);

    /* MAIN. */
    ages_result (AGES_CALL *player_create)(ages_plugin_ctx* ctx, ages_input_player* out_player);
    ages_result (AGES_CALL *player_destroy)(ages_plugin_ctx* ctx, ages_input_player player);
    /* MAIN. Higher priority is evaluated first and may consume keys. */
    ages_result (AGES_CALL *player_add_context)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t context_id,
                                                int32_t priority, uint32_t flags);
    ages_result (AGES_CALL *player_remove_context)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t context_id,
                                                   uint32_t flags);
    ages_result (AGES_CALL *player_clear_contexts)(ages_plugin_ctx* ctx, ages_input_player player);
    /* READ. AGES_ERR_NOT_FOUND if not applied. */
    ages_result (AGES_CALL *player_context_priority)(ages_plugin_ctx* ctx, ages_input_player player,
                                                     uint32_t context_id, int32_t* out_priority);
    /* MAIN. The input mode as tag ids: `tags` are the explicit tags, `expanded`
     * the same with every parent (tags->container_expand). */
    ages_result (AGES_CALL *player_set_mode)(ages_plugin_ctx* ctx, ages_input_player player,
                                             const uint32_t* tags, uint32_t tag_count,
                                             const uint32_t* expanded, uint32_t expanded_count);
    ages_result (AGES_CALL *player_set_params)(ages_plugin_ctx* ctx, ages_input_player player,
                                               const ages_input_player_params* params);
    /* MAIN. Focus was lost: release every key. */
    ages_result (AGES_CALL *player_flush)(ages_plugin_ctx* ctx, ages_input_player player);

    /* MAIN. Events are applied in order. Unregistered keys are skipped (AGES_ERR_NOT_FOUND). */
    ages_result (AGES_CALL *player_submit)(ages_plugin_ctx* ctx, ages_input_player player,
                                           const ages_input_key_event* events, uint32_t count);
    /* MAIN. For the next update only. */
    ages_result (AGES_CALL *inject)(ages_plugin_ctx* ctx, ages_input_player player,
                                    const ages_input_injection* injections, uint32_t count);
    /* MAIN. Injected at every update until stopped; calling again replaces the value. */
    ages_result (AGES_CALL *inject_start)(ages_plugin_ctx* ctx, ages_input_player player,
                                          const ages_input_injection* injection);
    ages_result (AGES_CALL *inject_stop)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t action_id);

    /* MAIN. Evaluate every player. dt >= 0, finite, real seconds. */
    ages_result (AGES_CALL *update)(ages_plugin_ctx* ctx, float dt);
    /* READ. The events of the last update. */
    ages_result (AGES_CALL *events)(ages_plugin_ctx* ctx, ages_input_event* out, uint32_t capacity,
                                    uint32_t* out_count);
    /* READ. An action the player has no mapping or injection for: AGES_ERR_NOT_FOUND. */
    ages_result (AGES_CALL *action_state)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t action_id,
                                          ages_input_action_state* out);
    ages_result (AGES_CALL *action_states)(ages_plugin_ctx* ctx, ages_input_player player,
                                           ages_input_action_state* out, uint32_t capacity, uint32_t* out_count);
    ages_result (AGES_CALL *mappings)(ages_plugin_ctx* ctx, ages_input_player player,
                                      ages_input_mapping_info* out, uint32_t capacity, uint32_t* out_count);

    /* MAIN. Select the key profile (0 = default); rebuilds. */
    ages_result (AGES_CALL *profile_set)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t profile_id);
    ages_result (AGES_CALL *remap_set)(ages_plugin_ctx* ctx, ages_input_player player, const ages_input_remap* remap);
    /* MAIN. Back to the default for one slot. */
    ages_result (AGES_CALL *remap_clear)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t profile_id,
                                         uint32_t name_id, int32_t slot, uint32_t device_class);
    /* MAIN. Every override of a profile; name_id nonzero: only that row. */
    ages_result (AGES_CALL *remap_reset)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t profile_id,
                                         uint32_t name_id);
    /* READ. All overrides, ordered by (profile, name, class, slot). */
    ages_result (AGES_CALL *remaps)(ages_plugin_ctx* ctx, ages_input_player player, ages_input_remap* out,
                                    uint32_t capacity, uint32_t* out_count);
    /* READ. Would mapping key_id to action_id in context_id collide with the
     * player's applied contexts? out_mappable is 0 when an issue in
     * blocking_mask was found. AGES_ERR_NOT_FOUND if the context is not applied. */
    ages_result (AGES_CALL *query_map_key)(ages_plugin_ctx* ctx, ages_input_player player, uint32_t context_id,
                                           uint32_t action_id, uint32_t key_id, uint32_t blocking_mask,
                                           ages_input_issue* out, uint32_t capacity, uint32_t* out_count,
                                           int32_t* out_mappable);
    /* READ / MAIN. The player's overrides and active profile as a state blob for save games. */
    ages_result (AGES_CALL *remaps_save)(ages_plugin_ctx* ctx, ages_input_player player, const ages_writer* out);
    ages_result (AGES_CALL *remaps_load)(ages_plugin_ctx* ctx, ages_input_player player, const void* blob,
                                         uint64_t size);
} ages_input_api;

AGES_END_C

#endif /* AGES_INPUT_H */
