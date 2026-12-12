// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Sessions and behaviors, shared by the table functions (src/interact_api.cpp)
// and the rules (epic/src/interact_rules.cpp).
#ifndef AGES_GPLAY_INTERACT_INTERNAL_HPP
#define AGES_GPLAY_INTERACT_INTERNAL_HPP

#include "src/iface_interact.hpp"

namespace ages {
namespace gplay {

constexpr uint32_t kMaxInteractionTasks = 32;

// One entry per task of the interaction asset, by its index there.
struct TaskState {
    uint32_t active;
    uint32_t order;       // when it was entered, for exits in reverse
    uint32_t task_index;  // the state machine's, for a task result
    uint32_t activation;
    uint32_t flag;        // removed the tag / was enabled / signalled / sync stage
    uint32_t found;       // FIND_SLOT: slot + 1, 0 = none
};

// Plain data apart from the two asset pointers, so the state blob takes it whole.
struct Session {
    Asset* interaction;
    Asset* object_def;  // null when none
    uint64_t interaction_id, object_def_id;
    uint64_t agent, object, claim;
    uint64_t behavior;  // registry id of the running behavior, 0 = none
    uint32_t slot, flags;
    uint32_t phase;     // AGES_GPLAY_PHASE_*
    uint32_t result, abort_reason;
    uint32_t next_order;
    uint32_t mirror_count, _pad0;
    ages_gplay_slot_snapshot mirror[AGES_GPLAY_MAX_SESSION_SLOTS];
    TaskState tasks[kMaxInteractionTasks];
};

struct Behavior {
    uint64_t id, agent, def_id, user, session;
};

struct InteractWorld {
    HandlePool session_pool;
    Array<Session> sessions;  // by pool slot index
    HandlePool behavior_pool;
    Array<Behavior> behaviors;  // each agent's entries are in its registry order
    explicit InteractWorld(Host host) : session_pool(host), sessions(host), behavior_pool(host), behaviors(host) {}
};

namespace interact {

void emit(ages_plugin_ctx& ctx, World& world, const ages_gplay_cmd& command);
// A command of a session, aimed at its slot.
ages_gplay_cmd command_of(const Session& s, ages_gplay_session id, uint32_t kind);

void begin(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id);
ages_result post_event(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, uint32_t event);
ages_result post_task(ages_plugin_ctx& ctx, World& world, Session& s, const ages_gplay_task_event& event);
void post_slot(ages_plugin_ctx& ctx, World& world, Session& s, ages_gplay_session id, const ages_gplay_slot_event& event);

// Registry: add returns the id (0 on out of memory), remove is false for a stale id.
uint64_t add_behavior(InteractWorld& w, uint64_t agent, uint64_t def_id, uint64_t user, uint64_t session);
bool remove_behavior(InteractWorld& w, uint64_t id);
void stop_behaviors(ages_plugin_ctx& ctx, World& world, uint64_t agent, uint64_t def_id);

}  // namespace interact
}  // namespace gplay
}  // namespace ages

#endif
