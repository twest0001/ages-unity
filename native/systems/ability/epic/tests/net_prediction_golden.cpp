// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Private/Tests/PredictionKeyTests.cpp
//           (System.AbilitySystem.PredictionKey.UnitTest and .ScopedPredictions)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// The original watches each key through callbacks; here Keys records what
// key_reject and key_catch_up return. A scoped prediction window is a key, and
// the original's FScopedDiscardPredictions is a dependent key that is dropped,
// caught up or rejected when the window closes.
#include "net_keys.hpp"
#include "tests/test_support.hpp"

using namespace ages;
using namespace ages::ab;

namespace {

struct State {
    bool accepted = false;
    bool rejected = false;
    bool acknowledged() const { return accepted || rejected; }
};

struct Keys {
    explicit Keys(Host h) : pending(h), out(h) {}
    KeyGen gen;
    Array<PendingKey> pending;
    Array<int16_t> out;
    State state[64];

    ages_ab_pkey fresh() { return key_make(gen, pending); }
    ages_ab_pkey dependent(const ages_ab_pkey& k) { return key_make_dependent(gen, pending, k); }
    void reject(const ages_ab_pkey& k)
    {
        out.clear();
        key_reject(pending, k.current, out);
        for (int16_t i : out) state[i].rejected = true;
    }
    void accept(const ages_ab_pkey& k)
    {
        out.clear();
        key_catch_up(pending, k.current, out);
        for (int16_t i : out) state[i].accepted = true;
    }
    State of(const ages_ab_pkey& k) const { return state[k.current]; }
};

#define NONE(k) CHECK(!keys.of(k).acknowledged() && !keys.of(k).rejected && !keys.of(k).accepted)
#define ACCEPTED(k) CHECK(keys.of(k).acknowledged() && keys.of(k).accepted && !keys.of(k).rejected)
#define REJECTED(k) CHECK(keys.of(k).acknowledged() && keys.of(k).rejected && !keys.of(k).accepted)

// UnitTest
void unit_test(Host host)
{
    {  // base key and dependent key
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        CHECK(base.current == dependent.base);
        CHECK(dependent.current > base.current);
    }
    {  // Base -> Dependent -> (Accept, Reject)
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        const ages_ab_pkey accept = keys.dependent(dependent);
        const ages_ab_pkey reject = keys.dependent(dependent);
        keys.reject(reject);
        REJECTED(reject);
        NONE(accept);
        NONE(dependent);
        NONE(base);
        keys.accept(accept);
        REJECTED(reject);
        ACCEPTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
    }
    {  // Base -> Dependent -> Accept -> Reject: reject first
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        const ages_ab_pkey accept = keys.dependent(dependent);
        const ages_ab_pkey reject = keys.dependent(accept);
        keys.reject(reject);
        REJECTED(reject);
        NONE(accept);
        NONE(dependent);
        NONE(base);
        keys.accept(accept);
        REJECTED(reject);
        ACCEPTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
    }
    // The original skips "accepting AcceptKey does not accept RejectKey" below
    // DepChain behaviour 2; with the default (1) it is accepted too.
    {
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        const ages_ab_pkey accept = keys.dependent(dependent);
        const ages_ab_pkey newer = keys.dependent(accept);
        keys.accept(accept);
        ACCEPTED(newer);
        ACCEPTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
    }
    {  // Base -> Dependent -> Reject -> Accept: reject takes Accept with it
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        const ages_ab_pkey reject = keys.dependent(dependent);
        const ages_ab_pkey accept = keys.dependent(reject);
        keys.reject(reject);
        REJECTED(reject);
        REJECTED(accept);
        NONE(dependent);
        NONE(base);
        keys.accept(accept);  // already rejected: it has lost its chain
        REJECTED(reject);
        REJECTED(accept);
        NONE(dependent);
        NONE(base);
        keys.accept(dependent);
        REJECTED(reject);
        REJECTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
    }
    {  // Base -> Dependent -> Reject -> Accept: accept first
        Keys keys(host);
        const ages_ab_pkey base = keys.fresh();
        const ages_ab_pkey dependent = keys.dependent(base);
        const ages_ab_pkey reject = keys.dependent(dependent);
        const ages_ab_pkey accept = keys.dependent(reject);
        keys.accept(accept);
        ACCEPTED(reject);
        ACCEPTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
        keys.reject(reject);  // already accepted
        ACCEPTED(reject);
        ACCEPTED(accept);
        ACCEPTED(dependent);
        ACCEPTED(base);
    }
}

// ScopedPredictions
void scoped_predictions(Host host)
{
    Keys keys(host);
    const ages_ab_pkey window = keys.fresh();
    CHECK(window.current > 0 && !(window.flags & AGES_AB_PKEY_SERVER_INITIATED));
    {  // discard, silently dropped: no key inside the window, nothing settles
        const ages_ab_pkey inside = {};
        keys.accept(inside);
        keys.reject(inside);
        NONE(window);
    }
    {  // discard, auto-accept
        const ages_ab_pkey inside = keys.dependent(window);
        keys.accept(inside);
        ACCEPTED(inside);
    }
    {  // discard, auto-reject: only the window's own key
        Keys fresh(host);
        const ages_ab_pkey outer = fresh.fresh();
        const ages_ab_pkey inside = fresh.dependent(outer);
        fresh.reject(inside);
        CHECK(fresh.of(inside).rejected);
        CHECK(!fresh.of(outer).acknowledged());
    }
    CHECK(window.current > 0);
}

// Wrap, server keys, the ack ring and stale keys (GameplayPrediction.cpp).
void generator_and_ring(Host host)
{
    Keys keys(host);
    keys.gen.next = 32767;
    CHECK(keys.fresh().current == 32767);
    CHECK(keys.fresh().current == 1);

    KeyGen server;
    const ages_ab_pkey s = key_make_server(server);
    CHECK(s.flags & AGES_AB_PKEY_SERVER_INITIATED);
    CHECK(keys.dependent(s).current == s.current);

    AckRing ring = {};
    const ages_ab_pkey a = {5, 0, 0, 0}, b = {37, 0, 0, 0};
    ack_put(ring, a);
    CHECK(ack_has(ring, 5));
    ack_put(ring, b);  // same slot
    CHECK(ack_has(ring, 37) && !ack_has(ring, 5));
    ack_put(ring, s);
    CHECK(!ack_has(ring, s.current));

    Array<PendingKey> pending(host);
    Array<int16_t> stale(host);
    const int16_t keys_in[] = {10, 200, 32700, 400};
    for (int16_t k : keys_in) pending.push(PendingKey{k, 0});
    key_stale(pending, 220, stale);
    // 10 and 32700 are more than 128 behind (over the wrap), 400 more than 128 ahead.
    CHECK(stale.size() == 3 && stale[0] == 10 && stale[1] == 32700 && stale[2] == 400);
    stale.clear();
    key_stale(pending, 1, stale);
    CHECK(stale.size() == 2 && stale[0] == 200 && stale[1] == 400);
}

}  // namespace

int main()
{
    TestHost th;
    {
        const Host host(&th.api);
        unit_test(host);
        scoped_predictions(host);
        generator_and_ring(host);
    }
    CHECK(th.live == 0);
    printf("AGES-PASS ABL-C-1\n");
    return 0;
}
