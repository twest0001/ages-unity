// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds hsm asset blobs in tests, and the "village" asset they share.
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

#include "ages/ages_hsm.h"

namespace assets {

// States are added parents-first; children of one state must be added together
// (siblings are contiguous in the blob).
struct Builder {
    struct State {
        ages_hsm_state_def def;
        std::vector<ages_hsm_transition_def> transitions;
        std::vector<ages_hsm_task_def> tasks;
        std::vector<ages_hsm_condition_def> enter;
        std::vector<std::vector<ages_hsm_condition_def>> transition_conditions;
    };
    std::vector<State> states;
    std::vector<ages_hsm_param_def> params;
    std::vector<std::pair<uint32_t, uint32_t>> task_ids; // (state, local index)

    uint32_t state(const char* name, uint32_t parent, uint32_t flags = 0)
    {
        State s = {};
        s.def.id = ages_name_id(name);
        s.def.flags = flags;
        s.def.parent = parent;
        const uint32_t index = static_cast<uint32_t>(states.size());
        states.push_back(s);
        if (parent != AGES_HSM_NONE) {
            ages_hsm_state_def& p = states[parent].def;
            if (!p.child_count) p.child_begin = index;
            ++p.child_count;
        }
        return index;
    }

    // Returns the task's index in the blob once all earlier states have theirs,
    // so add tasks in state order.
    uint32_t task(uint32_t state, uint32_t kind, uint32_t param_offset = 0, uint32_t param_count = 0)
    {
        const ages_hsm_task_def t = { kind, param_offset, param_count, 0 };
        states[state].tasks.push_back(t);
        uint32_t index = 0;
        for (uint32_t s = 0; s <= state; ++s)
            index += static_cast<uint32_t>(states[s].tasks.size());
        return index - 1;
    }

    uint32_t param(int32_t type, uint32_t default_bits)
    {
        params.push_back({ type, default_bits });
        return static_cast<uint32_t>(params.size() - 1);
    }

    // Returns the transition's index within its state.
    uint32_t on(uint32_t state, int32_t trigger, uint32_t target, int32_t priority = 0, const char* event = nullptr,
                float seconds = 0.0f)
    {
        ages_hsm_transition_def t = {};
        t.trigger = trigger;
        t.target = target;
        t.priority = priority;
        t.event_id = event ? ages_name_id(event) : 0;
        t.seconds = seconds;
        states[state].transitions.push_back(t);
        states[state].transition_conditions.emplace_back();
        return static_cast<uint32_t>(states[state].transitions.size() - 1);
    }

    void when(uint32_t state, uint32_t transition, uint32_t param, int32_t op, int32_t type, uint32_t bits)
    {
        states[state].transition_conditions[transition].push_back({ param, op, type, bits });
    }

    void enter_if(uint32_t state, uint32_t param, int32_t op, int32_t type, uint32_t bits)
    {
        states[state].enter.push_back({ param, op, type, bits });
    }

    std::vector<uint8_t> build() const
    {
        std::vector<ages_hsm_state_def> s;
        std::vector<ages_hsm_transition_def> tr;
        std::vector<ages_hsm_task_def> ta;
        std::vector<ages_hsm_condition_def> co;
        for (const State& st : states) {
            ages_hsm_state_def d = st.def;
            d.enter_cond_begin = static_cast<uint32_t>(co.size());
            d.enter_cond_count = static_cast<uint32_t>(st.enter.size());
            co.insert(co.end(), st.enter.begin(), st.enter.end());
            d.task_begin = static_cast<uint32_t>(ta.size());
            d.task_count = static_cast<uint32_t>(st.tasks.size());
            ta.insert(ta.end(), st.tasks.begin(), st.tasks.end());
            d.transition_begin = static_cast<uint32_t>(tr.size());
            d.transition_count = static_cast<uint32_t>(st.transitions.size());
            for (size_t i = 0; i < st.transitions.size(); ++i) {
                ages_hsm_transition_def t = st.transitions[i];
                t.cond_begin = static_cast<uint32_t>(co.size());
                t.cond_count = static_cast<uint32_t>(st.transition_conditions[i].size());
                co.insert(co.end(), st.transition_conditions[i].begin(), st.transition_conditions[i].end());
                tr.push_back(t);
            }
            s.push_back(d);
        }
        ages_hsm_asset_header h = {};
        h.magic = AGES_HSM_ASSET_MAGIC;
        h.version = AGES_HSM_ASSET_VERSION;
        h.header_size = sizeof(h);
        h.state_count = static_cast<uint32_t>(s.size());
        h.transition_count = static_cast<uint32_t>(tr.size());
        h.task_count = static_cast<uint32_t>(ta.size());
        h.condition_count = static_cast<uint32_t>(co.size());
        h.param_count = static_cast<uint32_t>(params.size());
        std::vector<uint8_t> out(sizeof(h));
        auto add = [&out](const void* p, size_t n) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            out.insert(out.end(), b, b + n);
        };
        add(s.data(), s.size() * sizeof(s[0]));
        add(tr.data(), tr.size() * sizeof(tr[0]));
        add(ta.data(), ta.size() * sizeof(ta[0]));
        add(co.data(), co.size() * sizeof(co[0]));
        add(params.data(), params.size() * sizeof(ages_hsm_param_def));
        h.total_size = static_cast<uint32_t>(out.size());
        memcpy(out.data(), &h, sizeof(h));
        return out;
    }
};

} // namespace assets

namespace village {

// Villager (three levels):
//   villager
//     idle            wait
//     work
//       find          find a bench
//       sit
//         walk        (only when not near)
//         use
//     flee            run
enum { kVillager, kIdle, kWork, kFlee, kFind, kSit, kWalk, kUse };
inline const char* const kStateNames[] = { "villager", "idle", "work", "flee", "find", "sit", "walk", "use" };
// Task indices follow state order.
enum { kTaskWait, kTaskRun, kTaskFind, kTaskWalk, kTaskUse };
inline const char* const kTaskNames[] = { "wait", "run", "find_bench", "walk", "use" };
enum { kParamNear, kParamDanger, kParamSpeed };

// `variant` differs only in the flee timeout, for asset replacement tests.
inline std::vector<uint8_t> asset(bool variant = false)
{
    assets::Builder b;
    const uint32_t root = b.state("villager", AGES_HSM_NONE);
    const uint32_t idle = b.state("idle", root), work = b.state("work", root), flee = b.state("flee", root);
    const uint32_t find = b.state("find", work), sit = b.state("sit", work);
    const uint32_t walk = b.state("walk", sit), use = b.state("use", sit);

    const uint32_t near_ = b.param(AGES_HSM_TYPE_I32, 0);
    const uint32_t danger = b.param(AGES_HSM_TYPE_F32, 0);
    const uint32_t speed = b.param(AGES_HSM_TYPE_F32, 0x3FC00000u); // 1.5

    b.task(idle, 10);
    b.task(flee, 14, speed, 1);
    b.task(find, 11);
    b.task(walk, 12, speed, 1);
    b.task(use, 13);

    b.enter_if(walk, near_, AGES_HSM_OP_NE, AGES_HSM_TYPE_I32, 1);

    float half = 0.5f;
    uint32_t half_bits;
    memcpy(&half_bits, &half, 4);
    const uint32_t scared = b.on(root, AGES_HSM_TRIGGER_CONDITION, flee);
    b.when(root, scared, danger, AGES_HSM_OP_GT, AGES_HSM_TYPE_F32, half_bits);
    b.on(root, AGES_HSM_TRIGGER_EVENT, AGES_HSM_TARGET_SUCCEEDED, 5, "quit");
    b.on(idle, AGES_HSM_TRIGGER_TIMEOUT, work, 0, nullptr, 1.0f);
    b.on(idle, AGES_HSM_TRIGGER_EVENT, work, 1, "wake");
    b.on(work, AGES_HSM_TRIGGER_EVENT, flee, 2, "alarm");
    b.on(work, AGES_HSM_TRIGGER_TASKS_FAILED, idle);
    b.on(find, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, sit);
    b.on(walk, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, use);
    b.on(use, AGES_HSM_TRIGGER_TASKS_SUCCEEDED, idle);
    b.on(flee, AGES_HSM_TRIGGER_TIMEOUT, idle, 0, nullptr, variant ? 0.75f : 0.5f);
    return b.build();
}

} // namespace village
