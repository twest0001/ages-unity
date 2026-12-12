// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI (activatable widget, containers, input router)
//           and Engine/Plugins/Runtime/CommonUI/Source/CommonInput (input subsystem)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Internal data model of ages_uiflow and the boundary between track A (flow:
// players, layers, screens, tree) and track B (input: catalog, bindings, input
// method, action bar). Lead-owned. Never crosses the ABI.
//
// Rules for all code behind this header: C++17 without exceptions, RTTI or std
// containers; memory through ages::Host; all public handles are validated by the
// caller of these functions (the plugin table in src/uiflow_plugin.cpp) before
// the call, except where a function says it validates.
#ifndef AGES_UIFLOW_EPIC_H
#define AGES_UIFLOW_EPIC_H

#include "ages/ages_uiflow.h"
#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace uiflow {

struct Catalog;  // defined by track B (src/uiflow_catalog.hpp)

// ---- objects -------------------------------------------------------------

// Indexed by HandlePool::index(id).
struct Screen {
    ages_uiflow_screen_desc desc;  // user, flags, priority, config
    uint64_t player;
    uint64_t layer;                // 0 unless pushed on a layer (or its root)
    uint64_t parent;               // 0 unless attached to a screen
    uint64_t focus_token;
    uint64_t activation_seq;       // Context::next_seq() at the last activation
    uint64_t attach_seq;           // at the last attach or push
    uint32_t active;
    uint32_t _pad0;
};

struct Binding {
    ages_uiflow_binding_desc desc;
    uint64_t player;
    uint64_t bind_seq;
    double hold_start;             // Context::now at the press
    float hold_resume;             // 0..1 left by a rollback
    float hold_progress;           // 0..1, as last reported
    float hold_time;               // of the key being held
    float rollback_time;           // 0 = not rolling back
    uint32_t hold_key;             // 0 = not held
    uint32_t is_back;              // the screen's back binding
};

struct Layer {
    explicit Layer(Host host) : screens(host), releasing(host) {}
    ages_uiflow_layer_desc desc;
    uint64_t id = 0;
    uint64_t player = 0;
    uint64_t create_seq = 0;
    uint64_t root_screen = 0;      // STACK only; also screens[0] when set
    uint64_t shown = 0;            // the screen the layer displays
    uint64_t incoming = 0;         // activated when the transition ends
    float transition_left = 0.0f;  // > 0 while transitioning (input_guard)
    Array<uint64_t> screens;       // STACK: bottom first. QUEUE: shown, then next first
    Array<uint64_t> releasing;     // left `screens` during a transition; SCREEN_RELEASED when it ends
};

// Named block or lock (UE: input type filter reasons and input locks; with
// several locks the highest input type wins).
struct InputTag {
    uint32_t id;
    int32_t input_type;
};

struct InputState {
    explicit InputState(Host host) : filters(host), locks(host) {}
    int32_t raw_type = AGES_UIFLOW_INPUT_KBM;      // last device used
    int32_t current_type = AGES_UIFLOW_INPUT_KBM;  // after locks
    uint32_t family_id = 0;
    uint32_t hardware_id = 0;
    double last_change = -1.0e9;
    double thrash_began = -1.0e9;
    int32_t recent_changes = 0;
    int32_t thrash_locked = 0;
    Array<InputTag> filters;
    Array<InputTag> locks;
};

struct Player {
    explicit Player(Host host)
        : layers(host), screens(host), bindings(host), held_keys(host), events(host), input(host) {}
    ages_uiflow_player_desc desc;
    uint64_t id = 0;
    uint64_t active_root = 0;
    uint64_t leaf = 0;
    ages_uiflow_input_config config;   // applied
    uint32_t flags = 0;                // AGES_UIFLOW_PLAYER_*
    uint32_t bar_dirty = 0;
    Array<uint64_t> layers;            // back to front (z, then create_seq)
    Array<uint64_t> screens;           // every screen of this player, creation order
    Array<uint64_t> bindings;          // dispatch order: priority desc, bind_seq asc
    Array<uint32_t> held_keys;
    Array<ages_uiflow_event> events;   // oldest first
    InputState input;
};

struct Context {
    explicit Context(Host h)
        : host(h), player_ids(h, AGES_UIFLOW_MAX_PLAYERS), layer_ids(h, AGES_UIFLOW_MAX_PLAYERS * AGES_UIFLOW_MAX_LAYERS),
          screen_ids(h, AGES_UIFLOW_MAX_SCREENS), binding_ids(h, AGES_UIFLOW_MAX_BINDINGS),
          players(h), layers(h), screens(h), bindings(h), catalogs(h) {}
    Host host;
    double now = 0.0;                  // sum of tick(dt); never wall time
    uint64_t seq = 0;
    uint64_t next_seq() { return ++seq; }
    HandlePool player_ids, layer_ids, screen_ids, binding_ids;
    Array<Player*> players;            // by slot index, null when free
    Array<Layer*> layers;              // by slot index, null when free
    Array<Screen> screens;             // by slot index
    Array<Binding> bindings;           // by slot index
    Array<Catalog*> catalogs;          // owned by track B

    // Null for a null, stale or foreign id.
    Player* player(uint64_t id) { return player_ids.valid(id) ? players[HandlePool::index(id)] : nullptr; }
    Layer* layer(uint64_t id) { return layer_ids.valid(id) ? layers[HandlePool::index(id)] : nullptr; }
    Screen* screen(uint64_t id) { return screen_ids.valid(id) ? &screens[HandlePool::index(id)] : nullptr; }
    Binding* binding(uint64_t id) { return binding_ids.valid(id) ? &bindings[HandlePool::index(id)] : nullptr; }
};

// ---- provided by track A (epic/flow_*.cpp) --------------------------------

// Queue an event. On overflow drops it, sets EVENTS_LOST and logs once.
void emit(Context& ctx, Player& player, const ages_uiflow_event& event);

// Screens that receive input now, in dispatch order: the active root's tree,
// children before their parent, siblings by (priority, activation_seq) highest
// first. Only active screens. Replaces the contents of `out`.
bool receiving_order(Context& ctx, const Player& player, Array<uint64_t>& out);

// The applied input mode (AGES_UIFLOW_MODE_*).
int32_t active_input_mode(const Player& player);

// The back behaviour of a BACK_HANDLER screen: BACK_REQUESTED or deactivate.
ages_result screen_back(Context& ctx, uint64_t screen);

// ---- provided by track B (epic/input_*.cpp, src/uiflow_catalog.cpp) -------

// Called by A once a player exists, from its desc.
ages_result input_player_init(Context& ctx, Player& player);
// Called by A when a BACK_HANDLER screen is created: bind desc.back_action_id.
ages_result back_binding_add(Context& ctx, Player& player, uint64_t screen);
// Called by A when a screen is destroyed.
void bindings_remove_for_screen(Context& ctx, Player& player, uint64_t screen);
// Called by A when a screen deactivates: cancel holds, report progress 0.
void holds_cancel_for_screen(Context& ctx, Player& player, uint64_t screen);
// Called by A from tick, after transitions: holds, rollbacks, thrash cooldown.
void input_tick(Context& ctx, Player& player, float dt);
// Called by A at the end of every MAIN call: raise ACTION_BAR_CHANGED if bar_dirty.
void action_bar_flush(Context& ctx, Player& player);
// Cancel every hold (catalog replaced, gamepad family changed).
void holds_cancel_all(Context& ctx, Player& player);
// Advance holds and rollbacks (from input_tick).
void holds_tick(Context& ctx, Player& player, float dt);
// Called by A from player_destroy, and by shutdown for the catalogs.
void bindings_remove_all(Context& ctx, Player& player);
void catalogs_destroy(Context& ctx);

// Table functions implemented by B; the plugin table forwards to them.
ages_result catalog_register(Context& ctx, uint64_t catalog_id, ages_cview blob);
ages_result catalog_unregister(Context& ctx, uint64_t catalog_id);
ages_result binding_add(Context& ctx, Player& player, const ages_uiflow_binding_desc& desc, uint64_t* out_binding);
ages_result binding_remove(Context& ctx, uint64_t binding);
ages_result input_key(Context& ctx, Player& player, const ages_uiflow_key_event& event, int32_t* out_route);
ages_result input_pointer(Context& ctx, Player& player, int32_t input_type, float magnitude, int32_t* out_blocked);
ages_result input_hardware(Context& ctx, Player& player, uint32_t hardware_id);
ages_result input_filter_set(Context& ctx, Player& player, int32_t input_type, uint32_t reason_id, bool block);
ages_result input_lock_set(Context& ctx, Player& player, uint32_t lock_id, int32_t input_type, bool locked);
ages_result action_bar(Context& ctx, const Player& player, ages_uiflow_bar_entry* out, uint32_t capacity,
                       uint32_t* out_count);
ages_result glyph(Context& ctx, const Player& player, uint32_t action_id, uint32_t* out_key_id,
                  uint32_t* out_glyph_id);

}  // namespace uiflow
}  // namespace ages

#endif  // AGES_UIFLOW_EPIC_H
