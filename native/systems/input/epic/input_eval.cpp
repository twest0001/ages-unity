// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedPlayerInput.cpp
//           (ProcessActionMappingEvent, PrepareInputDelegatesForEvaluation,
//           EvaluateInputDelegates, EvaluateKeyMapState, GetTriggerStateChangeEvent)
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/InputAction.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {
namespace {

bool raw_nonzero(const float v[3]) { return v[0] != 0.f || v[1] != 0.f || v[2] != 0.f; }

KeyState* find_state(Player& p, uint32_t key_id)
{
    for (KeyState& k : p.keys)
        if (k.key_id == key_id) return &k;
    return nullptr;
}

bool is_analog(const State& s, uint32_t key_id)
{
    const ages_input_key_desc* d = find_key(s, key_id);
    return d && (d->flags & (AGES_INPUT_KEY_ANALOG | AGES_INPUT_KEY_BUTTON_AXIS)) != 0;
}

bool considered_down(const State& s, const KeyState& k)
{
    return k.down || k.pressed || (is_analog(s, k.key_id) && raw_nonzero(k.raw));
}

bool valid_for_any(const State& s, uint32_t key_id)
{
    const ages_input_key_desc* d = find_key(s, key_id);
    return d && !(d->flags & AGES_INPUT_KEY_NOT_ANY) && d->virtual_of == AGES_INPUT_NONE;
}

// The key standing in for "any": the first one pressed, until it is released.
KeyState* any_key_state(const State& s, Player& p)
{
    for (KeyState& k : p.keys) {
        if (!valid_for_any(s, k.key_id)) continue;
        if (p.any_key == AGES_INPUT_NONE && considered_down(s, k)) {
            p.any_key = k.key_id;
            return &k;
        }
        if (k.key_id == p.any_key) {
            if (!considered_down(s, k)) p.any_key = AGES_INPUT_NONE;
            return &k;
        }
    }
    return nullptr;
}

// True if the mapping must be skipped; forgets the entry once the key is up.
bool ignored(Player& p, uint32_t key_id, uint32_t action_id, bool down)
{
    for (const IgnoredKey& i : p.ignored) {
        if (i.key_id != key_id || i.action_id != action_id) continue;
        if (down) return true;
        for (uint32_t k = p.ignored.size(); k-- > 0;)
            if (p.ignored[k].key_id == key_id) p.ignored.remove_at(k);
        return false;
    }
    return false;
}

// One key (or injection) acting on one action.
void process(const State& s, const Player& p, ActionInst& a, const float raw[3], bool active, bool always_tick,
             ModInst* mods, uint32_t mod_count, TrigInst* trigs, uint32_t trig_count, float dt)
{
    Tracker tracker{};
    if (active || always_tick) {
        if (!a.had_event) {  // first event of this update: start from zero
            a.had_event = 1;
            a.value = make_value(a.value.type, 0.f, 0.f, 0.f);
        }
        const int32_t type = a.value.type;
        const Value mod = apply_modifiers(s, p, mods, mod_count, make_value(type, raw[0], raw[1], raw[2]), dt);
        evaluate_triggers(p, tracker, trigs, trig_count, mod, dt);
        tracker.no_trigger_state = is_nonzero(mod) ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
        tracker.mapping_trigger_applied = trig_count > 0 ? 1 : 0;

        if (magnitude_sq(mod) != 0.f) {
            const ActionAsset* asset = find_action(s, a.action_id);
            const bool sum = asset && asset->header->accumulation == AGES_INPUT_ACCUMULATE_SUM;
            const int components = type > 1 ? type : 1;
            float merged[3] = {a.value.v[0], a.value.v[1], a.value.v[2]};
            for (int c = 0; c < components; ++c) {
                if (sum) merged[c] += mod.v[c];
                else if (fabsf(mod.v[c]) >= fabsf(merged[c])) merged[c] = mod.v[c];
            }
            a.value = make_value(type, merged[0], merged[1], merged[2]);
        }
    }
    // Keep the most triggered tracker; on equal state, one that evaluated triggers.
    const uint32_t have = tracker_state(a.tracker);
    const uint32_t got = tracker_state(tracker);
    const bool keep = have > got || (have == got && a.tracker.evaluated_triggers >= tracker.evaluated_triggers);
    if (!keep) a.tracker = tracker;
}

uint32_t transition(uint32_t last, uint32_t next)
{
    switch (last) {
    case AGES_INPUT_STATE_NONE:
        if (next == AGES_INPUT_STATE_ONGOING) return kEventStarted;
        if (next == AGES_INPUT_STATE_TRIGGERED) return kEventStartedAndTriggered;
        return kEventNone;
    case AGES_INPUT_STATE_ONGOING:
        if (next == AGES_INPUT_STATE_NONE) return kEventCanceled;
        return next == AGES_INPUT_STATE_ONGOING ? kEventOngoing : kEventTriggered;
    default:
        if (next == AGES_INPUT_STATE_TRIGGERED) return kEventTriggered;
        return next == AGES_INPUT_STATE_ONGOING ? kEventOngoing : kEventCompleted;
    }
}

uint32_t public_events(uint32_t internal)
{
    switch (internal) {
    case kEventStarted: return AGES_INPUT_STARTED;
    case kEventOngoing: return AGES_INPUT_ONGOING;
    case kEventCanceled: return AGES_INPUT_CANCELED;
    case kEventStartedAndTriggered: return AGES_INPUT_STARTED | AGES_INPUT_TRIGGERED;
    case kEventTriggered: return AGES_INPUT_TRIGGERED;
    case kEventCompleted: return AGES_INPUT_COMPLETED;
    default: return 0;
    }
}

// Drops instances unmapped by a rebuild and fixes the mappings' indices.
void remove_unmapped(Player& p)
{
    uint32_t write = 0;
    for (uint32_t read = 0; read < p.actions.size(); ++read) {
        if (p.actions[read].remove_after_update) continue;
        if (write != read) {
            p.actions[write] = p.actions[read];
            for (Mapping& m : p.mappings)
                if (m.action == read) m.action = write;
        }
        ++write;
    }
    while (p.actions.size() > write) p.actions.pop();
}

}  // namespace

ages_result evaluate_player(State& s, Player& p, float dt)
{
    if (p.rebuild_pending) {
        const ages_result r = rebuild(s, p);
        if (r != AGES_OK) return r;
    }
    p.time += double(dt);
    for (ActionInst& a : p.actions) a.had_event = 0;
    if (!p.injected.append(p.continuous.data(), p.continuous.size())) return AGES_ERR_OUT_OF_MEMORY;

    bool any_was_down = false;
    for (const KeyState& k : p.keys)
        any_was_down = any_was_down || (k.down_previous && valid_for_any(s, k.key_id));

    // 1. Keys, mapping by mapping.
    for (const Mapping& m : p.mappings) {
        KeyState* k = nullptr;
        bool was_down = false;
        if (m.key_id == AGES_INPUT_KEY_ANY) {
            k = any_key_state(s, p);
            was_down = any_was_down;
        } else {
            const ages_input_key_desc* d = find_key(s, m.key_id);
            k = find_state(p, d && d->virtual_of ? d->virtual_of : m.key_id);
            was_down = k && k->down_previous;
        }
        if (k && ignored(p, m.key_id, m.action_id, k->down != 0)) continue;

        float raw[3] = {0.f, 0.f, 0.f};
        bool down = false;
        if (k) {
            for (int c = 0; c < 3; ++c) raw[c] = k->raw[c];
            down = considered_down(s, *k);
            // pressed and released within one frame still counts
            if (down && k->pressed && k->released && !raw_nonzero(raw))
                for (int c = 0; c < 3; ++c) raw[c] = k->pressed_value[c];
        }
        process(s, p, p.actions[m.action], raw, down || was_down, (m.flags & kMapAlwaysTick) != 0,
                p.mods.data() + m.mod_first, m.mod_count, p.trigs.data() + m.trig_first, m.trig_count, dt);
    }

    // 2. Injections. One that stopped is released with a zero value first.
    const float zero[3] = {0.f, 0.f, 0.f};
    for (ActionInst& a : p.actions) {
        if (!a.injected_last_update) continue;
        bool still = false;
        for (const ages_input_injection& in : p.injected) still = still || in.action_id == a.action_id;
        if (still) continue;
        process(s, p, a, zero, true, false, nullptr, 0, nullptr, 0, dt);
        a.injected_last_update = 0;
    }
    for (const ages_input_injection& in : p.injected) {
        const uint32_t at = ensure_action(s, p, in.action_id);
        if (at == kNoAction) continue;
        process(s, p, p.actions[at], in.value, true, false, nullptr, 0, nullptr, 0, dt);
        p.actions[at].injected_last_update = 1;
    }
    p.injected.clear();

    // 3. Per action: its own modifiers and triggers, then the event.
    const bool paused = (p.params.flags & AGES_INPUT_PLAYER_PAUSED) != 0;
    for (ActionInst& a : p.actions) {
        uint32_t state = AGES_INPUT_STATE_NONE;
        if (a.had_event) {
            const Value before = a.value;
            a.value = apply_modifiers(s, p, p.action_mods.data() + a.mod_first, a.mod_count, a.value, dt);
            if (a.value.v[0] != before.v[0] || a.value.v[1] != before.v[1] || a.value.v[2] != before.v[2])
                a.tracker.no_trigger_state =
                    is_nonzero(a.value) ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
            const uint32_t from_mappings = tracker_state(a.tracker);
            state = evaluate_triggers(p, a.tracker, p.action_trigs.data() + a.trig_first, a.trig_count, a.value, dt);
            if (a.tracker.mapping_trigger_applied && from_mappings < state) state = from_mappings;
            const ActionAsset* asset = find_action(s, a.action_id);
            if (paused && !(asset && (asset->header->flags & AGES_INPUT_ACTION_TRIGGER_WHEN_PAUSED)))
                state = AGES_INPUT_STATE_NONE;
        }
        a.internal_event = transition(a.last_state, state);
        a.events = public_events(a.internal_event);
        a.last_state = state;
        if (state != AGES_INPUT_STATE_NONE) a.elapsed += dt;
        if (a.events & AGES_INPUT_TRIGGERED) a.triggered += dt;

        if (a.events) {
            ages_input_event e{};
            e.player.id = p.id;
            e.action_id = a.action_id;
            e.events = a.events;
            for (int c = 0; c < 3; ++c) e.value[c] = a.value.v[c];
            e.value_type = a.value.type;
            e.elapsed = a.elapsed;
            e.triggered = a.triggered;
            if (!s.events.push(e)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // 4. End of frame.
    for (ActionInst& a : p.actions) {
        if (!a.events || (a.events & (AGES_INPUT_CANCELED | AGES_INPUT_COMPLETED))) a.elapsed = 0.f;
        if (!(a.events & AGES_INPUT_TRIGGERED)) a.triggered = 0.f;
        a.tracker = Tracker{};
    }
    remove_unmapped(p);
    for (KeyState& k : p.keys) {
        k.down_previous = considered_down(s, k) ? 1 : 0;
        k.pressed = 0;
        k.released = 0;
        const ages_input_key_desc* d = find_key(s, k.key_id);
        if (d && (d->flags & AGES_INPUT_KEY_DELTA)) k.raw[0] = k.raw[1] = k.raw[2] = 0.f;
    }
    return AGES_OK;
}

}  // namespace input
}  // namespace ages
