/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_uiflow.h - UI flow: which screen is active, which screen gets input, and
 * which button prompts to show. Public C API of the "uiflow" system library.
 * It draws nothing: every change is queued as an event, and the host applies it
 * to its own widgets. Design: docs/systems/uiflow/DESIGN.md.
 *
 * The library never calls back into the host. Drain events_drain after every
 * input_key and tick, and after any batch of other calls.
 *
 * Names (action ids, key ids, glyph ids, family ids, layer ids) are
 * ages_name_id values. Key ids name a canonical string chosen by the host's
 * binding ("kb/escape", "pad/south"); the library hardcodes no key.
 *
 * Engine-neutral. Time is in seconds and only advances through tick().
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls.
 * There are no RANGE entries.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_UIFLOW_H
#define AGES_UIFLOW_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_UIFLOW_API_MAJOR 1u
#define AGES_UIFLOW_API_MINOR 0u
#define AGES_UIFLOW_STATE_SCHEMA 1u

/* System result codes. */
#define AGES_UIFLOW_ERR_CYCLE    -100 /* attaching would make a screen its own ancestor */
#define AGES_UIFLOW_ERR_IN_LAYER -101 /* the screen already is in a layer or has a parent */

/* Limits (also answered by desc->query: "max_players", "max_layers", ...). */
#define AGES_UIFLOW_MAX_PLAYERS 8u
#define AGES_UIFLOW_MAX_LAYERS 16u        /* per player */
#define AGES_UIFLOW_MAX_SCREENS 4096u
#define AGES_UIFLOW_MAX_DEPTH 16u         /* a root screen and its descendants */
#define AGES_UIFLOW_MAX_BINDINGS 8192u
#define AGES_UIFLOW_MAX_EVENTS 4096u      /* queued per player */
#define AGES_UIFLOW_MAX_CATALOGS 16u
#define AGES_UIFLOW_MAX_ACTIONS 4096u     /* per catalog */

AGES_DEFINE_HANDLE(ages_uiflow_player);
AGES_DEFINE_HANDLE(ages_uiflow_layer);
AGES_DEFINE_HANDLE(ages_uiflow_screen);
AGES_DEFINE_HANDLE(ages_uiflow_binding);

#define AGES_UIFLOW_INPUT_KBM     0
#define AGES_UIFLOW_INPUT_GAMEPAD 1
#define AGES_UIFLOW_INPUT_TOUCH   2
#define AGES_UIFLOW_INPUT_COUNT   3

#define AGES_UIFLOW_MODE_MENU 0 /* the UI takes input; unhandled keys do not reach the game */
#define AGES_UIFLOW_MODE_GAME 1
#define AGES_UIFLOW_MODE_ALL  2

#define AGES_UIFLOW_CAPTURE_NONE            0
#define AGES_UIFLOW_CAPTURE_PERMANENT       1
#define AGES_UIFLOW_CAPTURE_DURING_DOWN     2
#define AGES_UIFLOW_CAPTURE_DURING_RIGHT    3

#define AGES_UIFLOW_LOCK_NONE          0
#define AGES_UIFLOW_LOCK_ON_CAPTURE    1
#define AGES_UIFLOW_LOCK_ALWAYS        2
#define AGES_UIFLOW_LOCK_FULLSCREEN    3

#define AGES_UIFLOW_CONFIG_IGNORE_MOVE 1u
#define AGES_UIFLOW_CONFIG_IGNORE_LOOK 2u
#define AGES_UIFLOW_CONFIG_HIDE_CURSOR_DURING_CAPTURE 4u

/* ---- catalog asset blob ---------------------------------------------------- *
 * Little-endian, 4-byte aligned. In order, with no gaps:
 *   ages_uiflow_catalog_header,
 *   ages_uiflow_action_def[action_count],   (sorted by action_id, unique, nonzero)
 *   ages_uiflow_key_def[key_count],
 *   ages_uiflow_glyph_def[glyph_count],
 *   ages_uiflow_family_rule[rule_count].
 * total_size is exactly that sum. catalog_register validates every field.
 */
#define AGES_UIFLOW_CATALOG_MAGIC AGES_FOURCC('A', 'U', 'I', 'F')
#define AGES_UIFLOW_CATALOG_VERSION 1u

typedef struct ages_uiflow_catalog_header {
    uint32_t magic;       /* AGES_UIFLOW_CATALOG_MAGIC */
    uint32_t version;     /* AGES_UIFLOW_CATALOG_VERSION */
    uint32_t header_size; /* sizeof(ages_uiflow_catalog_header) */
    uint32_t total_size;  /* bytes of the whole blob */
    uint32_t action_count;
    uint32_t key_count;
    uint32_t glyph_count;
    uint32_t rule_count;
} ages_uiflow_catalog_header;
AGES_ASSERT_SIZE(ages_uiflow_catalog_header, 32);

#define AGES_UIFLOW_ACTION_BACK 1u /* a back action: sorted last in the action bar */

typedef struct ages_uiflow_action_def {
    uint32_t action_id;
    uint32_t display_id;  /* host-resolved text id */
    int32_t nav_priority; /* lower comes first in the action bar */
    uint32_t flags;       /* AGES_UIFLOW_ACTION_* */
    uint32_t key_begin, key_count; /* into the key array */
} ages_uiflow_action_def;
AGES_ASSERT_SIZE(ages_uiflow_action_def, 24);

/* One key of an action for one input type. For gamepads, entries whose family_id
 * equals the current family replace the family_id 0 entries of that action. */
typedef struct ages_uiflow_key_def {
    uint32_t key_id;
    int32_t input_type;   /* AGES_UIFLOW_INPUT_* */
    uint32_t family_id;   /* 0 = any; only meaningful for gamepads */
    float hold_time;      /* 0 = press, otherwise seconds to hold */
    float rollback_time;  /* seconds to drain a full bar after an early release; 0 = at once */
    uint32_t _pad0;
} ages_uiflow_key_def;
AGES_ASSERT_SIZE(ages_uiflow_key_def, 24);

typedef struct ages_uiflow_glyph_def {
    uint32_t key_id;
    uint32_t family_id;   /* 0 = any */
    uint32_t glyph_id;    /* host-resolved image id */
    uint32_t _pad0;
} ages_uiflow_glyph_def;
AGES_ASSERT_SIZE(ages_uiflow_glyph_def, 16);

typedef struct ages_uiflow_family_rule {
    uint32_t hardware_id; /* name id of the hardware name the host reports */
    uint32_t family_id;
} ages_uiflow_family_rule;
AGES_ASSERT_SIZE(ages_uiflow_family_rule, 8);

/* ---- creation descriptors (set size and version) --------------------------- */
typedef struct ages_uiflow_input_config {
    int32_t mode;          /* AGES_UIFLOW_MODE_* */
    int32_t mouse_capture; /* AGES_UIFLOW_CAPTURE_* */
    int32_t mouse_lock;    /* AGES_UIFLOW_LOCK_* */
    uint32_t flags;        /* AGES_UIFLOW_CONFIG_* */
} ages_uiflow_input_config;
AGES_ASSERT_SIZE(ages_uiflow_input_config, 16);

typedef struct ages_uiflow_player_desc {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_PLAYER_DESC_VERSION */
    uint64_t catalog_id;             /* 0 = no catalog (no key lookup, no glyphs) */
    uint64_t user;
    ages_uiflow_input_config default_config;
    uint32_t back_action_id;         /* action bound by BACK_HANDLER screens; 0 = none */
    uint32_t supported_inputs;       /* bit (1 << AGES_UIFLOW_INPUT_*) */
    int32_t initial_input;           /* AGES_UIFLOW_INPUT_* */
    uint32_t family_id;              /* initial gamepad family */
} ages_uiflow_player_desc;
#define AGES_UIFLOW_PLAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_player_desc, 56);

#define AGES_UIFLOW_LAYER_STACK 0 /* the newest screen is shown; closing it shows the one below */
#define AGES_UIFLOW_LAYER_QUEUE 1 /* screens are shown one at a time, first in first out */

typedef struct ages_uiflow_layer_desc {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_LAYER_DESC_VERSION */
    uint32_t id;                     /* name id, debugging */
    int32_t z;                       /* higher is in front; equal z: later created is in front */
    int32_t kind;                    /* AGES_UIFLOW_LAYER_* */
    float transition_duration;       /* seconds; 0 = immediate */
    uint64_t user;
} ages_uiflow_layer_desc;
#define AGES_UIFLOW_LAYER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_layer_desc, 32);

#define AGES_UIFLOW_SCREEN_BACK_HANDLER        1u  /* binds the player's back action */
#define AGES_UIFLOW_SCREEN_HOST_HANDLES_BACK   2u  /* raise BACK_REQUESTED instead of deactivating */
#define AGES_UIFLOW_SCREEN_BACK_IN_ACTION_BAR  4u
#define AGES_UIFLOW_SCREEN_AUTO_ACTIVATE       8u  /* activate when attached as a child */
#define AGES_UIFLOW_SCREEN_NO_ACTIVATION_FOCUS 16u /* never becomes the leaf */
#define AGES_UIFLOW_SCREEN_MODAL               32u /* layers below cannot take input while shown */
#define AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG    64u /* `config` is set; otherwise inherit */

typedef struct ages_uiflow_screen_desc {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_SCREEN_DESC_VERSION */
    uint64_t user;
    uint32_t flags;                  /* AGES_UIFLOW_SCREEN_* */
    int32_t priority;                /* among sibling children: higher is in front */
    ages_uiflow_input_config config;
} ages_uiflow_screen_desc;
#define AGES_UIFLOW_SCREEN_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_screen_desc, 40);

#define AGES_UIFLOW_BIND_CONSUME     1u /* stop routing when this binding matches */
#define AGES_UIFLOW_BIND_SHOW_IN_BAR 2u
#define AGES_UIFLOW_BIND_PERSISTENT  4u /* receives input whatever is active; screen may be 0 */
#define AGES_UIFLOW_BIND_FORCE_HOLD  8u /* mappings without a hold use the default hold time */

#define AGES_UIFLOW_KEY_PRESSED  0
#define AGES_UIFLOW_KEY_RELEASED 1
#define AGES_UIFLOW_KEY_REPEAT   2

#define AGES_UIFLOW_DEFAULT_HOLD_TIME 0.75f /* not bound to C#: float */

typedef struct ages_uiflow_binding_desc {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_BINDING_DESC_VERSION */
    ages_uiflow_screen screen;       /* 0 only with BIND_PERSISTENT */
    uint64_t user;
    uint32_t action_id;              /* nonzero; keys come from the catalog */
    uint32_t flags;                  /* AGES_UIFLOW_BIND_* */
    int32_t priority;                /* within one screen: higher first, then bind order */
    int32_t input_mode;              /* AGES_UIFLOW_MODE_* */
    int32_t key_event;               /* AGES_UIFLOW_KEY_*; holds ignore it */
    uint32_t display_id;             /* 0 = the action's display_id */
} ages_uiflow_binding_desc;
#define AGES_UIFLOW_BINDING_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_binding_desc, 48);

typedef struct ages_uiflow_key_event {
    uint32_t key_id;
    int32_t input_type;   /* AGES_UIFLOW_INPUT_* */
    int32_t event;        /* AGES_UIFLOW_KEY_* */
    uint32_t _pad0;
} ages_uiflow_key_event;
AGES_ASSERT_SIZE(ages_uiflow_key_event, 16);

/* input_key results. */
#define AGES_UIFLOW_ROUTE_UNHANDLED  0 /* give it to the game */
#define AGES_UIFLOW_ROUTE_HANDLED    1
#define AGES_UIFLOW_ROUTE_BLOCK_GAME 2 /* not used by the UI, but the game must not see it */

/* ---- events ---------------------------------------------------------------- *
 * Fields not named for a type are 0. `user` is the screen's user value for
 * screen events and the binding's for action and hold events. */
#define AGES_UIFLOW_EV_SCREEN_ACTIVATED      1  /* screen, layer */
#define AGES_UIFLOW_EV_SCREEN_DEACTIVATED    2  /* screen, layer */
#define AGES_UIFLOW_EV_SCREEN_RELEASED       3  /* screen, layer: left the layer */
#define AGES_UIFLOW_EV_TRANSITION_BEGIN      4  /* layer, screen = incoming or 0, value = duration */
#define AGES_UIFLOW_EV_TRANSITION_END        5  /* layer, screen = incoming or 0 */
#define AGES_UIFLOW_EV_LEAF_CHANGED          6  /* screen = new leaf or 0, user = its focus token */
#define AGES_UIFLOW_EV_BACK_REQUESTED        7  /* screen (HOST_HANDLES_BACK) */
#define AGES_UIFLOW_EV_ACTION_FIRED          8  /* binding, screen, arg = action id */
#define AGES_UIFLOW_EV_HOLD_PRESSED          9  /* binding, arg = action id */
#define AGES_UIFLOW_EV_HOLD_PROGRESS         10 /* binding, arg = action id, value = 0..1 */
#define AGES_UIFLOW_EV_HOLD_RELEASED         11 /* binding, arg = action id */
#define AGES_UIFLOW_EV_INPUT_CONFIG_CHANGED  12 /* arg = mode; read the rest with player_info */
#define AGES_UIFLOW_EV_INPUT_METHOD_CHANGED  13 /* arg = AGES_UIFLOW_INPUT_* */
#define AGES_UIFLOW_EV_FAMILY_CHANGED        14 /* arg = family id */
#define AGES_UIFLOW_EV_ACTION_BAR_CHANGED    15

typedef struct ages_uiflow_event {
    int32_t type;      /* AGES_UIFLOW_EV_* */
    uint32_t arg;
    ages_uiflow_layer layer;
    ages_uiflow_screen screen;
    ages_uiflow_binding binding;
    uint64_t user;
    float value;
    uint32_t _pad0;
} ages_uiflow_event;
AGES_ASSERT_SIZE(ages_uiflow_event, 48);

/* ---- queries (the caller sets size and version) ---------------------------- */
#define AGES_UIFLOW_PLAYER_EVENTS_LOST 1u /* the queue overflowed since the last drain */

typedef struct ages_uiflow_player_info {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_PLAYER_INFO_VERSION */
    uint64_t user;
    ages_uiflow_screen active_root;
    ages_uiflow_screen leaf;
    ages_uiflow_input_config config; /* the applied config */
    int32_t input_type;
    uint32_t family_id;
    uint32_t flags;                  /* AGES_UIFLOW_PLAYER_* */
    uint32_t pending_events;
} ages_uiflow_player_info;
#define AGES_UIFLOW_PLAYER_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_player_info, 64);

typedef struct ages_uiflow_layer_info {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_LAYER_INFO_VERSION */
    uint64_t user;
    ages_uiflow_screen shown;        /* 0 if empty */
    uint32_t id;
    int32_t z;
    int32_t kind;
    float transition_duration;
    uint32_t screen_count;           /* root screen included */
    uint32_t input_guard;            /* 1 while transitioning: block pointer input to the layer */
} ages_uiflow_layer_info;
#define AGES_UIFLOW_LAYER_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_layer_info, 48);

typedef struct ages_uiflow_screen_info {
    uint32_t size; uint32_t version; /* AGES_UIFLOW_SCREEN_INFO_VERSION */
    uint64_t user;
    ages_uiflow_player player;
    ages_uiflow_layer layer;         /* 0 for a child or a detached screen */
    ages_uiflow_screen parent;       /* 0 if none */
    uint32_t flags;
    int32_t priority;
    uint32_t active;                 /* 0 or 1 */
    uint32_t receiving;              /* 0 or 1: under the active root */
    uint32_t child_count;
    uint32_t _pad0;
} ages_uiflow_screen_info;
#define AGES_UIFLOW_SCREEN_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_uiflow_screen_info, 64);

#define AGES_UIFLOW_BAR_HOLD       1u
#define AGES_UIFLOW_BAR_BACK       2u
#define AGES_UIFLOW_BAR_PERSISTENT 4u

typedef struct ages_uiflow_bar_entry {
    ages_uiflow_binding binding;
    uint64_t user;
    uint32_t action_id;
    uint32_t display_id;
    uint32_t key_id;      /* for the current input type and family */
    uint32_t glyph_id;    /* 0 if the catalog has none */
    int32_t nav_priority;
    uint32_t flags;       /* AGES_UIFLOW_BAR_* */
    float hold_progress;  /* 0..1 */
    uint32_t _pad0;
} ages_uiflow_bar_entry;
AGES_ASSERT_SIZE(ages_uiflow_bar_entry, 48);

/* List functions write min(total, capacity) items, set *out_count to the total
 * and return AGES_ERR_BUFFER_TOO_SMALL if capacity < total. */
typedef struct ages_uiflow_api {
    uint32_t size; uint32_t version; /* sizeof(ages_uiflow_api), AGES_UIFLOW_API_MINOR */

    /* MAIN: the blob is validated and copied (stride 1). Catalogs are not part of
     * the state blob; the host re-registers them before state_load. Replacing an
     * id cancels active holds of players that use it. */
    ages_result (AGES_CALL *catalog_register)(ages_plugin_ctx* ctx, uint64_t catalog_id, ages_cview blob);
    /* MAIN: AGES_ERR_STATE while a player uses it. */
    ages_result (AGES_CALL *catalog_unregister)(ages_plugin_ctx* ctx, uint64_t catalog_id);

    /* MAIN */
    ages_result (AGES_CALL *player_create)(ages_plugin_ctx* ctx, const ages_uiflow_player_desc* desc,
                                           ages_uiflow_player* out_player);
    /* MAIN: destroys its layers, screens, bindings and events. */
    ages_result (AGES_CALL *player_destroy)(ages_plugin_ctx* ctx, ages_uiflow_player player);
    /* MAIN */
    ages_result (AGES_CALL *layer_create)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                          const ages_uiflow_layer_desc* desc, ages_uiflow_layer* out_layer);
    /* MAIN: releases every screen in it first, without a transition. */
    ages_result (AGES_CALL *layer_destroy)(ages_plugin_ctx* ctx, ages_uiflow_layer layer);
    /* MAIN: releases every screen except the root screen. */
    ages_result (AGES_CALL *layer_clear)(ages_plugin_ctx* ctx, ages_uiflow_layer layer);

    /* MAIN: detached and inactive. */
    ages_result (AGES_CALL *screen_create)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                           const ages_uiflow_screen_desc* desc, ages_uiflow_screen* out_screen);
    /* MAIN: deactivates it, removes it from its layer or parent, detaches its
     * children (which stay alive) and removes its bindings. */
    ages_result (AGES_CALL *screen_destroy)(ages_plugin_ctx* ctx, ages_uiflow_screen screen);
    /* MAIN: add to a layer. A stack shows it; a queue shows it when its turn comes. */
    ages_result (AGES_CALL *layer_push)(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen);
    /* MAIN: the shown screen is deactivated first; others are released at once. */
    ages_result (AGES_CALL *layer_remove)(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen);
    /* MAIN: the permanent bottom screen of a STACK; only while the layer is empty. */
    ages_result (AGES_CALL *layer_set_root)(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen);
    /* MAIN: make `child` a nested activatable of `parent`. */
    ages_result (AGES_CALL *screen_attach)(ages_plugin_ctx* ctx, ages_uiflow_screen parent, ages_uiflow_screen child);
    /* MAIN: deactivates it first. */
    ages_result (AGES_CALL *screen_detach)(ages_plugin_ctx* ctx, ages_uiflow_screen child);
    /* MAIN: no effect (AGES_OK) if already in that state. */
    ages_result (AGES_CALL *screen_activate)(ages_plugin_ctx* ctx, ages_uiflow_screen screen);
    /* MAIN */
    ages_result (AGES_CALL *screen_deactivate)(ages_plugin_ctx* ctx, ages_uiflow_screen screen);
    /* MAIN: what the back action does: AGES_ERR_STATE without BACK_HANDLER. */
    ages_result (AGES_CALL *screen_back)(ages_plugin_ctx* ctx, ages_uiflow_screen screen);
    /* MAIN: an opaque token for the host's focused element, given back in LEAF_CHANGED. */
    ages_result (AGES_CALL *screen_focus_set)(ages_plugin_ctx* ctx, ages_uiflow_screen screen, uint64_t token);

    /* MAIN */
    ages_result (AGES_CALL *binding_add)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                         const ages_uiflow_binding_desc* desc, ages_uiflow_binding* out_binding);
    /* MAIN */
    ages_result (AGES_CALL *binding_remove)(ages_plugin_ctx* ctx, ages_uiflow_binding binding);

    /* MAIN: one key event; *out_route = AGES_UIFLOW_ROUTE_*. */
    ages_result (AGES_CALL *input_key)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                       const ages_uiflow_key_event* event, int32_t* out_route);
    /* MAIN: pointer, axis or touch activity that is not a key. Ignored when
     * magnitude is 0. *out_blocked = 1 if the input type is filtered. */
    ages_result (AGES_CALL *input_pointer)(ages_plugin_ctx* ctx, ages_uiflow_player player, int32_t input_type,
                                           float magnitude, int32_t* out_blocked);
    /* MAIN: the hardware name of the gamepad in use (name id), mapped by the catalog's rules. */
    ages_result (AGES_CALL *input_hardware)(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t hardware_id);
    /* MAIN: block an input type while any reason blocks it. */
    ages_result (AGES_CALL *input_filter_set)(ages_plugin_ctx* ctx, ages_uiflow_player player, int32_t input_type,
                                              uint32_t reason_id, int32_t block);
    /* MAIN: force the current input type while the named lock is set. */
    ages_result (AGES_CALL *input_lock_set)(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t lock_id,
                                            int32_t input_type, int32_t locked);
    /* MAIN: advance holds, transitions and thrash timers of every player. */
    ages_result (AGES_CALL *tick)(ages_plugin_ctx* ctx, float dt);

    /* MAIN: move up to `capacity` queued events, oldest first, into out_events. */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                          ages_uiflow_event* out_events, uint32_t capacity,
                                          uint32_t* out_count, uint32_t* out_remaining);

    /* READ */
    ages_result (AGES_CALL *player_info)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                         ages_uiflow_player_info* out_info);
    /* READ */
    ages_result (AGES_CALL *layer_info)(ages_plugin_ctx* ctx, ages_uiflow_layer layer,
                                        ages_uiflow_layer_info* out_info);
    /* READ */
    ages_result (AGES_CALL *screen_info)(ages_plugin_ctx* ctx, ages_uiflow_screen screen,
                                         ages_uiflow_screen_info* out_info);
    /* READ: bottom first (stack) or next first (queue). */
    ages_result (AGES_CALL *layer_screens)(ages_plugin_ctx* ctx, ages_uiflow_layer layer,
                                           ages_uiflow_screen* out_screens, uint32_t capacity, uint32_t* out_count);
    /* READ: attach order. */
    ages_result (AGES_CALL *screen_children)(ages_plugin_ctx* ctx, ages_uiflow_screen screen,
                                             ages_uiflow_screen* out_screens, uint32_t capacity, uint32_t* out_count);
    /* READ: the entries of the action bar, in display order. */
    ages_result (AGES_CALL *action_bar)(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                        ages_uiflow_bar_entry* out_entries, uint32_t capacity, uint32_t* out_count);
    /* READ: the key and glyph an action shows now; AGES_ERR_NOT_FOUND if it has no key. */
    ages_result (AGES_CALL *glyph)(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t action_id,
                                   uint32_t* out_key_id, uint32_t* out_glyph_id);
} ages_uiflow_api;
AGES_ASSERT_SIZE(ages_uiflow_api, 8 + 34 * 8);

AGES_END_C

#endif /* AGES_UIFLOW_H */
