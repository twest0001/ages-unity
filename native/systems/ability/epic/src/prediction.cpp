// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/GameplayPrediction.cpp, Public/GameplayPrediction.h (FPredictionKey
//           generation and dependent keys, FPredictionKeyDelegates Reject / CatchUpTo /
//           AddDependency, FReplicatedPredictionKeyMap and FReplicatedPredictionKeyItem::OnRep),
//           Private/AbilitySystemComponent_Abilities.cpp (InternalServerTryActivateAbility,
//           ServerEndAbility, ServerCancelAbility, ReplicateEndOrCancelAbility, the
//           bServerRespectsRemoteAbilityCancellation rule)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// The original keeps a global map from key to callbacks. Here the pending list
// holds only the dependency edges (key -> prev); callers act on the returned
// keys. An edge through a settled key is cut, as when the original removes that
// key's map entry.
#include "net.hpp"
#include "net_keys.hpp"

#include "ages/epic/ages_ability_defs.h"

namespace ages {
namespace ab {

static_assert(kGenericCancel == AGES_AB_GENERIC_CANCEL && kGenericInputPressed == AGES_AB_GENERIC_INPUT_PRESSED &&
                  kGenericInputReleased == AGES_AB_GENERIC_INPUT_RELEASED &&
                  kActModeConfirmed == AGES_AB_ACTMODE_CONFIRMED,
              "net.hpp copies of the definition constants");
static_assert(kNetPredicted == AGES_AB_NETEXEC_LOCAL_PREDICTED && kNetLocalOnly == AGES_AB_NETEXEC_LOCAL_ONLY &&
                  kNetServerInitiated == AGES_AB_NETEXEC_SERVER_INITIATED &&
                  kNetServerOnly == AGES_AB_NETEXEC_SERVER_ONLY,
              "iface_net.hpp copies of the execution policies");

namespace {

constexpr int16_t kKeyMax = 32767;

int16_t next_key(KeyGen& gen)
{
    const int16_t key = gen.next > 0 ? gen.next : int16_t(1);
    gen.next = key == kKeyMax ? int16_t(1) : int16_t(key + 1);
    return key;
}

int32_t find(const Array<PendingKey>& pending, int16_t key)
{
    for (uint32_t i = 0; i < pending.size(); ++i)
        if (pending[i].key == key) return int32_t(i);
    return -1;
}

bool contains(const Array<int16_t>& keys, uint32_t from, int16_t key)
{
    for (uint32_t i = from; i < keys.size(); ++i)
        if (keys[i] == key) return true;
    return false;
}

// A fresh key replaces any leftover entry with the same number (after a wrap).
bool add(Array<PendingKey>& pending, int16_t key, int16_t prev)
{
    key_drop(pending, key);
    return pending.push(PendingKey{key, prev});
}

// Remove `key` and the pending keys connected to it: newer ones only, or both ways.
void settle(Array<PendingKey>& pending, int16_t key, bool older_too, Array<int16_t>& out)
{
    if (find(pending, key) < 0) return;
    const uint32_t first = out.size();
    if (!out.push(key)) return;
    for (uint32_t i = first; i < out.size(); ++i) {
        const int16_t at = out[i];
        for (const PendingKey& p : pending) {
            if (p.prev == at && !contains(out, first, p.key)) out.push(p.key);
            if (older_too && p.key == at && p.prev && find(pending, p.prev) >= 0 && !contains(out, first, p.prev))
                out.push(p.prev);
        }
    }
    for (uint32_t i = first; i < out.size(); ++i) key_drop(pending, out[i]);
}

const ages_ab_ability_def* definition(const Grant& g)
{
    return reinterpret_cast<const ages_ab_ability_def*>(g.def->blob);
}

}  // namespace

ages_ab_pkey key_make(KeyGen& gen, Array<PendingKey>& pending)
{
    ages_ab_pkey key = {};
    const int16_t current = next_key(gen);
    if (add(pending, current, 0)) key.current = current;
    return key;
}

ages_ab_pkey key_make_dependent(KeyGen& gen, Array<PendingKey>& pending, const ages_ab_pkey& from)
{
    if (from.flags & AGES_AB_PKEY_SERVER_INITIATED) return from;
    if (from.current <= 0) return key_make(gen, pending);
    ages_ab_pkey key = {};
    const int16_t current = next_key(gen);
    // Depending on an already settled key brings it back, as the original does.
    if (find(pending, from.current) < 0 && !pending.push(PendingKey{from.current, 0})) return key;
    if (!add(pending, current, from.current)) return key;
    key.current = current;
    key.base = from.base ? from.base : from.current;
    return key;
}

ages_ab_pkey key_make_server(KeyGen& gen)
{
    ages_ab_pkey key = {};
    key.current = next_key(gen);
    key.flags = AGES_AB_PKEY_SERVER_INITIATED;
    return key;
}

bool key_is_pending(const Array<PendingKey>& pending, int16_t key) { return find(pending, key) >= 0; }

void key_drop(Array<PendingKey>& pending, int16_t key)
{
    const int32_t i = find(pending, key);
    if (i >= 0) pending.remove_at(uint32_t(i));
}

void key_reject(Array<PendingKey>& pending, int16_t key, Array<int16_t>& out)
{
    settle(pending, key, false, out);
}

// DepChainBehavior 1 (the original's default): a newer key accepted implies the
// older ones, and an older one accepted still implies the newer ones.
void key_catch_up(Array<PendingKey>& pending, int16_t key, Array<int16_t>& out)
{
    settle(pending, key, true, out);
}

// The original's StaleKeyBehavior 0 (caught up). Its default now drops the
// callbacks, which here would leave predicted copies applied for good.
void key_stale(const Array<PendingKey>& pending, int16_t acked, Array<int16_t>& out)
{
    if (acked <= 0) return;
    for (const PendingKey& p : pending) {
        int32_t d = int32_t(acked) - int32_t(p.key);
        if (d < 0) d += kKeyMax;
        if (d > kKeyStaleLag && kKeyMax - d > kKeyStaleLag) out.push(p.key);
    }
}

void ack_put(AckRing& ring, const ages_ab_pkey& key)
{
    if (key.current <= 0 || (key.flags & AGES_AB_PKEY_SERVER_INITIATED)) return;
    ring.slot[key.current % kKeyAckSlots] = key;
}

bool ack_has(const AckRing& ring, int16_t key)
{
    return key > 0 && ring.slot[key % kKeyAckSlots].current == key;
}

int32_t net_exec_policy(const Grant& g) { return definition(g)->net_execution; }

bool net_remote_may_activate(const Grant& g)
{
    const int32_t security = definition(g)->net_security;
    return security != AGES_AB_NETSEC_SERVER_ONLY_EXECUTION && security != AGES_AB_NETSEC_SERVER_ONLY;
}

bool net_remote_may_terminate(const Grant& g, bool cancelled)
{
    const ages_ab_ability_def* d = definition(g);
    if (d->net_security == AGES_AB_NETSEC_SERVER_ONLY_TERMINATION || d->net_security == AGES_AB_NETSEC_SERVER_ONLY)
        return false;
    return !cancelled || (d->flags & AGES_AB_ABL_SERVER_RESPECTS_REMOTE_CANCEL) != 0;
}

bool net_client_reports_end(const Grant& g)
{
    const ages_ab_ability_def* d = definition(g);
    return (d->net_execution == AGES_AB_NETEXEC_LOCAL_PREDICTED ||
            d->net_execution == AGES_AB_NETEXEC_SERVER_INITIATED) &&
           d->net_security != AGES_AB_NETSEC_SERVER_ONLY_TERMINATION && d->net_security != AGES_AB_NETSEC_SERVER_ONLY;
}

}  // namespace ab
}  // namespace ages
