// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputActionValue.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputAction.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputTriggers.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputModifiers.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/EnhancedPlayerInput.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Runtime structures of the input library and the internal functions that cross
// file boundaries. C++17 without exceptions, RTTI or std containers. Nothing
// here crosses the ABI.
//
// Owner: track A. Track B reads these and implements the functions marked (B).
// ages::Array holds trivially copyable types only, so a Player (which owns
// Arrays) is created with Host::create and kept by pointer.

#pragma once

#include <math.h>
#include <stdint.h>

#include "ages/ages_input.h"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace input {

constexpr float kKindaSmall = 1.e-4f;  // upstream KINDA_SMALL_NUMBER
constexpr float kSmall = 1.e-8f;       // upstream SMALL_NUMBER

// ---- values -----------------------------------------------------------------
struct Value {
    float v[3];
    int32_t type;  // AGES_INPUT_VALUE_*
};

// Components the type does not use are zero.
inline Value make_value(int32_t type, float x, float y, float z)
{
    Value r = {{x, y, z}, type};
    if (type == AGES_INPUT_VALUE_BOOL || type == AGES_INPUT_VALUE_AXIS1) r.v[1] = 0.f;
    if (type != AGES_INPUT_VALUE_AXIS3) r.v[2] = 0.f;
    return r;
}
// Upstream GetMagnitudeSq: only the components of the type.
inline float magnitude_sq(const Value& a)
{
    switch (a.type) {
    case AGES_INPUT_VALUE_AXIS2: return a.v[0] * a.v[0] + a.v[1] * a.v[1];
    case AGES_INPUT_VALUE_AXIS3: return a.v[0] * a.v[0] + a.v[1] * a.v[1] + a.v[2] * a.v[2];
    default: return a.v[0] * a.v[0];
    }
}
// Upstream IsNonZero: all three components.
inline bool is_nonzero(const Value& a)
{
    return a.v[0] * a.v[0] + a.v[1] * a.v[1] + a.v[2] * a.v[2] >= kKindaSmall * kKindaSmall;
}

// ---- modifier and trigger instances -----------------------------------------
struct ModState {
    float a[3];  // Smooth: average value. SmoothDelta: previous value.
    float b[3];  // SmoothDelta: current delta.
    float zero_time;
    float total_time;  // Smooth: starts at 0.0083
    uint32_t samples;
    int32_t a_type;
};

struct ModInst {
    ages_input_modifier_def def;
    const float* curves;  // the owning asset's float array; refreshed at rebuild
    ModState state;
};

constexpr uint32_t kTrigHeldDone = 1u;       // Hold: has already triggered
constexpr uint32_t kTrigAwaitingTap = 2u;    // RepeatedTap

struct TrigState {
    float last_value[3];
    int32_t last_type;
    float held;
    uint32_t flags;      // kTrig*
    int32_t count;       // Pulse trigger count, RepeatedTap taps
    uint32_t _pad0;
    double repeat_time;  // RepeatedTap deadline, in Player::time
};

struct TrigInst {
    ages_input_trigger_def def;
    TrigState state;
};

// Upstream FTriggerStateTracker.
struct Tracker {
    uint8_t no_trigger_state;  // AGES_INPUT_STATE_*, used when no trigger was evaluated
    uint8_t evaluated_triggers;
    uint8_t found_active;
    uint8_t any_explicit;
    uint8_t found_explicit;
    uint8_t not_all_implicit;  // inverted so that a zeroed Tracker is the initial one
    uint8_t blocking;
    uint8_t mapping_trigger_applied;
};

inline uint32_t tracker_state(const Tracker& t)
{
    if (!t.evaluated_triggers) return t.no_trigger_state;
    if (t.blocking) return AGES_INPUT_STATE_NONE;
    if ((!t.found_explicit || t.any_explicit) && !t.not_all_implicit) return AGES_INPUT_STATE_TRIGGERED;
    return t.found_active ? AGES_INPUT_STATE_ONGOING : AGES_INPUT_STATE_NONE;
}

// ---- assets ------------------------------------------------------------------
// `blob` is a validated, 4-byte aligned copy owned by the registry; the other
// pointers point into it.
struct ActionAsset {
    uint32_t id;
    uint32_t _pad0;
    uint8_t* blob;
    uint32_t size;
    uint32_t _pad1;
    const ages_input_action_header* header;
    const ages_input_modifier_def* modifiers;
    const ages_input_trigger_def* triggers;
    const float* floats;
};

struct ContextAsset {
    uint32_t id;
    uint32_t _pad0;
    uint8_t* blob;
    uint32_t size;
    uint32_t _pad1;
    const ages_input_context_header* header;
    const ages_input_profile_def* profiles;
    const ages_input_mapping_def* mappings;
    const ages_input_modifier_def* modifiers;
    const ages_input_trigger_def* triggers;
    const float* floats;
    const uint8_t* query;
};

// ---- per player ---------------------------------------------------------------
struct KeyState {
    uint32_t key_id;
    float raw[3];
    float pressed_value[3];  // value of the last press this frame
    uint8_t down;
    uint8_t down_previous;
    uint8_t pressed;         // presses since the last update (saturating)
    uint8_t released;
};

struct AppliedContext {
    uint32_t context_id;
    int32_t priority;
    uint32_t registrations;
};

constexpr uint32_t kMapAlwaysTick = 1u << 16;  // plus AGES_INPUT_MAPPING_* in the low bits

// A resolved mapping, in evaluation order.
struct Mapping {
    uint32_t context_id;
    uint32_t action_id;
    uint32_t key_id;
    uint32_t name_id;
    int32_t priority;
    uint32_t flags;
    uint32_t mod_first, mod_count;    // into Player::mods
    uint32_t trig_first, trig_count;  // into Player::trigs
    uint32_t action;                  // index into Player::actions
};

// Upstream ETriggerEventInternal, in rising firing priority.
enum : uint32_t {
    kEventNone,
    kEventCompleted,
    kEventStarted,
    kEventOngoing,
    kEventCanceled,
    kEventStartedAndTriggered,
    kEventTriggered
};

// Upstream FInputActionInstance. Survives rebuilds while the action is mapped.
struct ActionInst {
    uint32_t action_id;
    Value value;
    Tracker tracker;
    uint32_t last_state;  // AGES_INPUT_STATE_*
    uint32_t internal_event;
    uint32_t events;  // public AGES_INPUT_* bits of the last update
    float elapsed;
    float triggered;
    uint32_t mod_first, mod_count;    // into Player::action_mods
    uint32_t trig_first, trig_count;  // into Player::action_trigs
    uint8_t had_event;                // a mapping or injection touched it this update
    uint8_t remove_after_update;      // unmapped by a rebuild; reports once, then goes
    uint8_t injected_last_update;
    uint8_t _pad0;
};

struct IgnoredKey {
    uint32_t key_id;
    uint32_t action_id;
};

struct Player {
    Host host;
    uint64_t id = 0;
    ages_input_player_params params{};
    uint32_t profile_id = 0;
    uint32_t any_key = 0;  // key standing in for AGES_INPUT_KEY_ANY
    double time = 0.0;     // sum of dt
    bool rebuild_pending = false;
    bool flush_actions_pending = false;
    bool ignore_held_pending = true;

    Array<AppliedContext> contexts;
    Array<uint32_t> mode_tags;
    Array<uint32_t> mode_expanded;
    Array<KeyState> keys;                    // sorted by key_id
    Array<Mapping> mappings;
    Array<ModInst> mods;
    Array<TrigInst> trigs;
    Array<ActionInst> actions;
    Array<ModInst> action_mods;
    Array<TrigInst> action_trigs;
    Array<IgnoredKey> ignored;
    Array<ages_input_injection> injected;    // one-shot, this update
    Array<ages_input_injection> continuous;
    Array<ages_input_remap> remaps;          // sorted by (profile_id, name_id, device_class, slot)
};

// ---- library context ----------------------------------------------------------
struct State {
    Host host;
    Array<ages_input_key_desc> keys;  // sorted by id
    Array<ActionAsset> actions;       // sorted by id
    Array<ContextAsset> contexts;     // sorted by id
    HandlePool pool;
    Array<Player*> players;           // by HandlePool::index
    Array<ages_input_event> events;   // of the last update
};

// Lookups (A, src/input_assets.cpp). Null if unknown.
const ages_input_key_desc* find_key(const State& s, uint32_t key_id);
const ActionAsset* find_action(const State& s, uint32_t action_id);
const ContextAsset* find_context(const State& s, uint32_t context_id);

// Registry (A, src/input_assets.cpp). Blobs are untrusted and fully validated;
// the caller marks players for a rebuild on success.
ages_result register_keys(State& s, const ages_input_key_desc* keys, uint32_t count);
ages_result register_action(State& s, uint32_t action_id, const void* blob, uint64_t size);
ages_result unregister_action(State& s, uint32_t action_id);
ages_result register_context(State& s, uint32_t context_id, const void* blob, uint64_t size);
ages_result unregister_context(State& s, uint32_t context_id);
void free_assets(State& s);

// ---- evaluation (A) -------------------------------------------------------------
Value apply_modifiers(const State& s, const Player& p, ModInst* mods, uint32_t count, Value value, float dt);
// Updates the trackers in `t` for every trigger (no early out) and returns its state.
uint32_t evaluate_triggers(const Player& p, Tracker& t, TrigInst* trigs, uint32_t count, const Value& value, float dt);
// Applies pending context, profile and remap changes. Keeps trigger and modifier
// state of mappings that survive (same action, key and chain types).
ages_result rebuild(State& s, Player& p);
// Index of the player's instance of an action, creating it from the asset if
// needed; kNoAction if the action is unknown or memory ran out.
constexpr uint32_t kNoAction = 0xFFFFFFFFu;
uint32_t ensure_action(const State& s, Player& p, uint32_t action_id);
// One player's frame; appends to s.events.
ages_result evaluate_player(State& s, Player& p, float dt);

// ---- remapping (B, epic/input_profiles.cpp; the lead wrote the first version) ---
// Device class for slot matching: gamepad, touch, gesture bits of the key.
uint32_t device_class(const State& s, uint32_t key_id);
// The keys one default mapping resolves to under the player's overrides (the
// slot rule is at ages_input_remap). Writes at most `capacity` ids, leaving
// unbound slots out, and returns the count. `mapping` is an element of
// context.mappings inside [first, first + count), the active profile's range.
uint32_t resolve_keys(const State& s, const Player& p, const ContextAsset& context, uint32_t profile_mappings_first,
                      uint32_t profile_mappings_count, const ages_input_mapping_def& mapping, uint32_t* out,
                      uint32_t capacity);

// A player with default parameters and empty arrays (src/input_state.cpp).
void init_player(Player& p, const Host& host);

// ---- conflicts (B, epic/input_conflicts.cpp) --------------------------------------
ages_result query_map_key(const State& s, const Player& p, uint32_t context_id, uint32_t action_id, uint32_t key_id,
                          uint32_t blocking_mask, ages_input_issue* out, uint32_t capacity, uint32_t* out_count,
                          int32_t* out_mappable);

// ---- state blobs (B, src/input_state.cpp) -------------------------------------------
ages_result save_state(const State& s, const ages_writer* out);
ages_result load_state(State& s, const void* blob, uint64_t size);
ages_result save_remaps(const State& s, const Player& p, const ages_writer* out);
ages_result load_remaps(State& s, Player& p, const void* blob, uint64_t size);

}  // namespace input
}  // namespace ages
