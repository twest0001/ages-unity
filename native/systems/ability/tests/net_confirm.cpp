// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-2, confirmation: no value leaves [server before, server after] while a
// prediction is confirmed, the cost is paid once, and each predicted cue gets
// exactly one OnActive and one Removed.
#include "net_fixture.hpp"

using namespace netfix;

namespace {

void confirm(uint32_t rtt, uint32_t jitter, uint32_t loss, uint64_t seed)
{
    Net net(rtt, jitter, loss, seed);
    const uint32_t me = net.add_actor(true);
    net.server.grant(net.on_server(me), kCast);
    net.run(30);
    const ages_ab_actor a = net.on_client(me);
    CHECK(net.mismatches() == 0);
    net.client.clear_events();
    net.server.clear_events();

    const ages_ab_activate_result r = net.client.activate(net.client.grant_of(a, kCast));
    CHECK(r.result == AGES_AB_ACT_OK && r.pkey.current > 0);
    CHECK(net.client.value(a, name_id("Mana")) == 70.0f);
    CHECK(net.client.value(a, name_id("MoveSpeed")) == 700.0f);
    CHECK(net.client.value(a, name_id("Health")) == 60.0f);
    net.flush();
    net.run(220);  // the round trip, then the buff runs out

    net.client.drain();
    for (const ages_ab_event& e : net.client.events) {
        if (e.kind != AGES_AB_EV_ATTRIBUTE_CHANGED || e.actor.id != a.id) continue;
        if (e.tag == name_id("Mana")) CHECK(e.f0 >= 70.0f && e.f0 <= 100.0f);
        if (e.tag == name_id("Health")) CHECK(e.f0 >= 50.0f && e.f0 <= 60.0f);
        if (e.tag == name_id("MoveSpeed")) CHECK(e.f0 >= 600.0f && e.f0 <= 700.0f);
    }
    // One change each way: predicted, then expired. Confirmation changes nothing.
    int mana = 0, health = 0, speed = 0;
    for (const ages_ab_event& e : net.client.events) {
        if (e.kind != AGES_AB_EV_ATTRIBUTE_CHANGED || e.actor.id != a.id) continue;
        mana += e.tag == name_id("Mana");
        health += e.tag == name_id("Health");
        speed += e.tag == name_id("MoveSpeed");
    }
    CHECK(mana == 1);
    CHECK(health == 1);
    CHECK(speed == 2);
    CHECK(events_of(net.client.events, AGES_AB_EV_PREDICTION) >= 1);
    for (const ages_ab_event& e : net.client.events)
        if (e.kind == AGES_AB_EV_PREDICTION) CHECK(e.i1 == 1);
    CHECK(cues(net.client.events, "Cue.Buff", AGES_AB_CUE_ON_ACTIVE) == 1);
    CHECK(cues(net.client.events, "Cue.Buff", AGES_AB_CUE_REMOVED) == 1);
    CHECK(cues(net.client.events, "Cue.Cast", AGES_AB_CUE_EXECUTED) == 1);
    CHECK(net.client.value(a, name_id("Mana")) == 70.0f);
    CHECK(net.server.value(net.on_server(me), name_id("Mana")) == 70.0f);
    CHECK(net.client.active(a) == 0 && net.server.active(net.on_server(me)) == 0);
    CHECK(net.client.tags(a, tag("Status.Casting")) == 0);
    CHECK(net.mismatches() == 0);
    net.healthy();
}

// The same, with a proxy watching: it sees the result, never a prediction.
void proxy()
{
    Net net;
    const uint32_t me = net.add_actor(true);
    const uint32_t other = net.add_actor(false);
    net.server.grant(net.on_server(other), kCast);
    net.run(10);
    net.client.clear_events();
    net.server.activate(net.server.grant_of(net.on_server(other), kCast));
    net.run(20);
    const ages_ab_actor p = net.on_client(other);
    CHECK(net.client.value(p, name_id("Mana")) == 70.0f);
    CHECK(net.client.value(p, name_id("MoveSpeed")) == 700.0f);
    CHECK(net.client.tags(p, tag("Status.Buffed")) == 1);
    CHECK(net.client.active(p) == 0);
    net.run(200);
    CHECK(net.client.tags(p, tag("Status.Buffed")) == 0);
    net.client.drain();
    CHECK(cues(net.client.events, "Cue.Buff", AGES_AB_CUE_ON_ACTIVE) == 1);
    CHECK(cues(net.client.events, "Cue.Buff", AGES_AB_CUE_REMOVED) == 1);
    CHECK(net.mismatches() == 0);
    (void)me;
    net.healthy();
}

}  // namespace

int main()
{
    section("ABL-C-2 confirm: no dip, cost once, cues once", [] {
        confirm(100, 0, 0, 1);
        confirm(300, 60, 100, 2);
        confirm(20, 0, 0, 3);
    });
    section("ABL-C-2 confirm: simulated proxy", proxy);
    return g_failures ? 1 : 0;
}
