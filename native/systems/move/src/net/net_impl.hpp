// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The net side's per-world and per-character data (World::net, Character::net),
// kept for AGES_MOVE_WORLD_NETWORKED worlds only. This file's existence switches
// src/net_stub.cpp off (see src/net_api.hpp).
#ifndef AGES_MOVE_NET_IMPL_HPP
#define AGES_MOVE_NET_IMPL_HPP

#include <stddef.h>
#include <stdint.h>

#include "epic/np/np.hpp"
#include "src/net/packet.hpp"
#include "src/runtime.hpp"

namespace ages {
namespace move {
namespace net {

struct NetWorld {
    int64_t pending_from;  // tick to re-simulate from, or AGES_MOVE_NO_TICK
    uint32_t resimulating;
    uint32_t _pad0;
};

// Which client tick's input the server had last used after a server tick.
struct Consumed {
    int64_t tick;        // server tick, -1: empty
    int64_t input_tick;  // -1: none yet
};

// A POD with no padding: the MVNT chunk writes it as it is.
struct NetCharacter {
    // ---- authority: the remote client's inputs
    sim::np::RemoteInput remote;
    uint32_t has_remote;    // an input packet arrived: inputs come from here now
    uint32_t consumed_any;
    ages_move_input last_input;  // the one last used, decayed while repeating
    int64_t ring_tick[sim::np::kInputCapacity];
    ages_move_input ring[sim::np::kInputCapacity];

    // ---- autonomous: reconciliation
    int64_t last_state_tick;  // newest server tick received, -1: none
    int64_t correction_tick;  // local tick that starts from `correction`
    uint32_t has_correction;
    uint32_t diverged;        // the correction differed enough to roll back
    uint32_t fresh;           // arrived in this net_receive, not yet compared
    uint32_t report;          // raise AGES_MOVE_EVENT_CORRECTED
    ages_vec3 error;          // position before the correction minus after
    uint32_t smoothing;       // shown_before is waiting for the re-simulation to end
    ages_vec3 shown_before;
    uint32_t _pad0;
    sim::FullState correction;

    // ---- simulated: the authority's samples
    sim::np::ProxyBuffer proxy;

    // ---- authority, per history slot (saved as far as the history reaches)
    Consumed consumed[AGES_MOVE_MAX_HISTORY];
};
static_assert(offsetof(NetCharacter, correction) == 3520, "no padding");
static_assert(offsetof(NetCharacter, proxy) == 3520 + sizeof(sim::FullState), "no padding");
static_assert(offsetof(NetCharacter, consumed) == 3520 + sizeof(sim::FullState) + sizeof(sim::np::ProxyBuffer),
              "no padding");

inline NetWorld* net_of(const World& w) { return static_cast<NetWorld*>(w.net); }
inline NetCharacter* net_of(const Character& c) { return static_cast<NetCharacter*>(c.net); }

// Called by tick_end before it writes a character's events.
void tick_events(Character& c);

}  // namespace net
}  // namespace move
}  // namespace ages

#endif
