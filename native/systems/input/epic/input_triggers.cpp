// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/InputTriggers.cpp
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputTriggers.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/InputAction.cpp (EvaluateTriggers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {
namespace {

bool actuated(const ages_input_trigger_def& def, const Value& v)
{
    return magnitude_sq(v) >= def.actuation * def.actuation;
}

uint32_t chord_state(const Player& p, uint32_t action_id)
{
    for (const ActionInst& a : p.actions) {
        if (a.action_id == action_id) return tracker_state(a.tracker);
    }
    return AGES_INPUT_STATE_NONE;
}

// Time held while actuated (upstream UInputTriggerTimedBase).
float next_held(const Player& p, const TrigInst& t, float dt)
{
    const bool dilated = (t.def.flags & AGES_INPUT_TRIG_TIME_DILATION) != 0;
    return t.state.held + (dilated ? dt * p.params.time_dilation : dt);
}

uint32_t timed(const Player& p, TrigInst& t, bool is_actuated, float dt)
{
    if (!is_actuated) {
        t.state.held = 0.f;
        return AGES_INPUT_STATE_NONE;
    }
    t.state.held = next_held(p, t, dt);
    return AGES_INPUT_STATE_ONGOING;
}

uint32_t update_trigger(const Player& p, TrigInst& t, const Value& value, float dt)
{
    const ages_input_trigger_def& def = t.def;
    TrigState& st = t.state;
    const bool now = actuated(def, value);
    const bool before =
        actuated(def, make_value(st.last_type, st.last_value[0], st.last_value[1], st.last_value[2]));

    switch (def.type) {
    case AGES_INPUT_TRIG_DOWN:
        return now ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
    case AGES_INPUT_TRIG_PRESSED:
        return now && !before ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
    case AGES_INPUT_TRIG_RELEASED:
        if (now) return AGES_INPUT_STATE_ONGOING;
        return before ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
    case AGES_INPUT_TRIG_HOLD: {
        const uint32_t state = timed(p, t, now, dt);
        const bool first = (st.flags & kTrigHeldDone) == 0;
        if (st.held >= def.p0) {
            st.flags |= kTrigHeldDone;
            const bool repeat = (def.flags & AGES_INPUT_TRIG_ONE_SHOT) == 0;
            return first || repeat ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_NONE;
        }
        st.flags &= ~kTrigHeldDone;
        return state;
    }
    case AGES_INPUT_TRIG_HOLD_AND_RELEASE: {
        // taken before `timed` resets the duration on the release frame
        const float held = next_held(p, t, dt);
        const uint32_t state = timed(p, t, now, dt);
        if (held >= def.p0 && state == AGES_INPUT_STATE_NONE) return AGES_INPUT_STATE_TRIGGERED;
        return state;
    }
    case AGES_INPUT_TRIG_TAP: {
        const float last_held = st.held;
        const uint32_t state = timed(p, t, now, dt);
        if (before && state == AGES_INPUT_STATE_NONE && last_held < def.p0) return AGES_INPUT_STATE_TRIGGERED;
        if (st.held >= def.p0) return AGES_INPUT_STATE_NONE;
        return state;
    }
    case AGES_INPUT_TRIG_REPEATED_TAP: {
        const float last_held = st.held;
        uint32_t state = timed(p, t, now, dt);
        const bool single = before && state == AGES_INPUT_STATE_NONE && last_held < def.p0;
        const bool within = p.time <= st.repeat_time;
        const bool awaiting = (st.flags & kTrigAwaitingTap) != 0;
        if (st.count > 0 || awaiting || (single && before)) state = AGES_INPUT_STATE_ONGOING;

        if (!within && (st.count > 0 || awaiting)) {
            state = AGES_INPUT_STATE_NONE;
        } else if (st.held >= def.p0) {
            state = AGES_INPUT_STATE_NONE;
        } else if (single && within) {
            ++st.count;
            state = st.count >= def.i0 - 1 ? AGES_INPUT_STATE_TRIGGERED : AGES_INPUT_STATE_ONGOING;
        }
        if (single) {
            st.repeat_time = p.time + double(def.p1);
            st.flags |= kTrigAwaitingTap;
        }
        if (state == AGES_INPUT_STATE_NONE || state == AGES_INPUT_STATE_TRIGGERED) {
            st.count = 0;
            st.flags &= ~kTrigAwaitingTap;
        }
        return state;
    }
    case AGES_INPUT_TRIG_PULSE: {
        const uint32_t state = timed(p, t, now, dt);
        if (state != AGES_INPUT_STATE_ONGOING) {
            st.count = 0;
            return state;
        }
        if (def.i0 != 0 && st.count >= def.i0) return AGES_INPUT_STATE_NONE;
        const int32_t due = (def.flags & AGES_INPUT_TRIG_ON_START) ? st.count : st.count + 1;
        if (st.held > def.p0 * float(due)) {
            ++st.count;
            return AGES_INPUT_STATE_TRIGGERED;
        }
        return state;
    }
    case AGES_INPUT_TRIG_CHORD:
    case AGES_INPUT_TRIG_CHORD_BLOCKER:
        return chord_state(p, def.action_id);
    default:
        return AGES_INPUT_STATE_NONE;
    }
}

}  // namespace

uint32_t evaluate_triggers(const Player& p, Tracker& t, TrigInst* trigs, uint32_t count, const Value& value, float dt)
{
    for (uint32_t i = 0; i < count; ++i) {  // no early out: every trigger keeps its own time
        TrigInst& trig = trigs[i];
        t.evaluated_triggers = 1;
        const uint32_t state = update_trigger(p, trig, value, dt);
        for (int c = 0; c < 3; ++c) trig.state.last_value[c] = value.v[c];
        trig.state.last_type = value.type;

        switch (trig.def.type) {
        case AGES_INPUT_TRIG_CHORD:  // implicit
            if (state != AGES_INPUT_STATE_TRIGGERED) {
                t.not_all_implicit = 1;
                t.blocking = 1;
            }
            if (state != AGES_INPUT_STATE_NONE) t.found_active = 1;
            break;
        case AGES_INPUT_TRIG_CHORD_BLOCKER:
            if (state == AGES_INPUT_STATE_TRIGGERED) t.blocking = 1;
            break;
        default:  // explicit
            t.found_explicit = 1;
            if (state == AGES_INPUT_STATE_TRIGGERED) t.any_explicit = 1;
            if (state != AGES_INPUT_STATE_NONE) t.found_active = 1;
            break;
        }
    }
    return tracker_state(t);
}

}  // namespace input
}  // namespace ages
