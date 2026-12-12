// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Prediction keys and the network rules of an ability, as seen by own code.
// Implemented in epic/src/prediction.cpp (derived).
//
// A key is an int16 in [1, 32767] that names one client-side attempt. Keys are
// compared for equality only. A dependent key hangs off an earlier one: when
// the earlier key is rejected, so is every key that depends on it; catching up
// a key catches up the whole chain around it.
#ifndef AGES_AB_NET_KEYS_HPP
#define AGES_AB_NET_KEYS_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

inline constexpr int32_t kKeyAckSlots = 32;     // ack ring size, index = key % 32
inline constexpr int32_t kKeyStaleLag = 4 * 32; // keys further than this from an ack are stale

struct KeyGen {
    int16_t next = 1;
};

// A key nothing has settled yet, and the pending key it depends on (0 = none).
struct PendingKey {
    int16_t key;
    int16_t prev;
};

// Server: the keys it has accepted for one actor. Client: the ring it last saw.
struct AckRing {
    ages_ab_pkey slot[kKeyAckSlots];
};

// A key with no dependency, registered as pending. Zero key on out of memory.
ages_ab_pkey key_make(KeyGen&, Array<PendingKey>&);
// A key depending on `from`. A server-initiated `from` is returned unchanged.
ages_ab_pkey key_make_dependent(KeyGen&, Array<PendingKey>&, const ages_ab_pkey& from);
// A server-initiated key (never pending: the client does not predict it).
ages_ab_pkey key_make_server(KeyGen&);

bool key_is_pending(const Array<PendingKey>&, int16_t key);
// Drop a key without settling it.
void key_drop(Array<PendingKey>&, int16_t key);
// The server refused `key`: remove it and everything depending on it from the
// pending list and append them to `out`. Nothing happens if it is not pending.
void key_reject(Array<PendingKey>&, int16_t key, Array<int16_t>& out);
// The server accepted `key`: the same for the whole dependency chain around it.
void key_catch_up(Array<PendingKey>&, int16_t key, Array<int16_t>& out);
// Pending keys too far from the acknowledged `acked` to ever be acknowledged
// (their ack was overwritten, or they never reached the server).
void key_stale(const Array<PendingKey>&, int16_t acked, Array<int16_t>& out);

void ack_put(AckRing&, const ages_ab_pkey&);
bool ack_has(const AckRing&, int16_t key);

/* ---- what an ability definition allows over the network -------------------- */
// AGES_AB_NETEXEC_* of the grant's definition (same values as kNet*).
int32_t net_exec_policy(const Grant&);
// May the owning client ask the server to activate it?
bool net_remote_may_activate(const Grant&);
// May the owning client end (cancelled = false) or cancel it on the server?
bool net_remote_may_terminate(const Grant&, bool cancelled);
// Does an activation on a client report its own end to the server?
bool net_client_reports_end(const Grant&);

}  // namespace ab
}  // namespace ages

#endif
