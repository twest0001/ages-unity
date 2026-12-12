// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-world networking state (World::net) and the calls shared by net.cpp
// (journal, messages, hooks) and net_state.cpp (replicated state, ANET chunk).
//
// What is predicted is journalled under a key. A caught-up key drops the
// predicted copies (the server's replicated ones are already there); a rejected
// key undoes its records newest first.
#ifndef AGES_AB_NET_HPP
#define AGES_AB_NET_HPP

#include "iface_net.hpp"
#include "net_keys.hpp"

namespace ages {
namespace ab {

// Values of the definitions header used here (checked against the defs in epic/src).
inline constexpr int32_t kActModeConfirmed = 3;  // AGES_AB_ACTMODE_CONFIRMED
inline constexpr int32_t kGenericCancel = 1;
inline constexpr int32_t kGenericInputPressed = 2;
inline constexpr int32_t kGenericInputReleased = 3;

inline constexpr uint32_t kMaxOutbox = 4096;  // unread messages; more are dropped with a log

struct NetRecord {
    int16_t key;
    int16_t kind;  // kJournal*
    int32_t count;
    uint64_t actor;
    uint64_t handle;
    uint32_t tag;
    uint32_t _pad0;
};

// Client: the local copy of a server effect.
struct EffectMirror {
    uint64_t actor;
    uint64_t server;
    uint64_t local;
};

// Client: what the server's loose tag or cue counts last added here.
struct CountMirror {
    uint64_t actor;
    uint32_t tag;
    int32_t count;
    uint32_t cue;  // 1: a cue count, 0: a loose tag count
    uint32_t _pad0;
};

struct ActorNet {
    uint64_t actor;
    uint64_t read_stamp;  // client: stamp of the newest snapshot applied
    AckRing ring;
};

struct Journal {
    explicit Journal(Host h)
        : pending(h), records(h), outbox(h), actors(h), effects(h), counts(h), early(h)
    {
    }
    KeyGen gen;         // client keys
    KeyGen server_gen;  // server-initiated keys
    uint32_t counter = 0;
    uint64_t quiet_end = 0;  // activation whose end came from the other side
    Array<PendingKey> pending;
    Array<NetRecord> records;  // application order
    Array<ages_ab_net_msg> outbox;
    Array<ActorNet> actors;
    Array<EffectMirror> effects;
    Array<CountMirror> counts;
    Array<ages_ab_net_msg> early;  // client: ACTIVATE_OK ahead of its grant
};

Journal* net_get(World&);  // MAIN; null on out of memory
ActorNet* net_actor(Journal&, uint64_t actor, bool create);
// The dirty stamp a change made now would get.
uint64_t net_stamp(const World&);
// The id of a grant that every peer uses.
inline uint64_t net_grant_id(const Grant& g) { return g.net_id ? g.net_id : g.handle; }
Grant* net_find_grant(Actor&, uint64_t grant_net_id);
void net_send(World&, const ages_ab_net_msg&);

// Client: the server accepted or refused `key`. Settles its chain.
void net_ack_key(World&, int16_t key);
void net_refuse_key(World&, int16_t key);
// Client: replay ACTIVATE_OKs that waited for a grant.
void net_flush_early(World&);
// Reactions, one attribute recompute and queued work after network changes.
void net_settle_actor(World&, uint64_t actor);
// Drop everything held for an actor that no longer exists.
void net_forget_actor(Journal&, uint64_t actor);

// API entry points implemented in net_state.cpp.
ages_result AGES_CALL net_dirty_actors_api(ages_plugin_ctx*, ages_ab_world, uint64_t, ages_ab_actor*, uint32_t,
                                           uint32_t*, uint64_t*);
ages_result AGES_CALL net_write_actor_api(ages_plugin_ctx*, ages_ab_world, ages_ab_actor, int32_t,
                                          const ages_writer*);
ages_result AGES_CALL net_read_actor_api(ages_plugin_ctx*, ages_ab_world, ages_ab_actor, const void*, uint64_t);

}  // namespace ab
}  // namespace ages

#endif
