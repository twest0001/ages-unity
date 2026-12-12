// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-5: 4 execution policies x 4 security policies x who asks, and requests
// that security forbids are logged and ignored.
#include "net_fixture.hpp"

using namespace netfix;

namespace {

bool may_activate(int32_t security)
{
    return security == AGES_AB_NETSEC_CLIENT_OR_SERVER || security == AGES_AB_NETSEC_SERVER_ONLY_TERMINATION;
}
bool may_terminate(int32_t security)
{
    return security == AGES_AB_NETSEC_CLIENT_OR_SERVER || security == AGES_AB_NETSEC_SERVER_ONLY_EXECUTION;
}

struct One {
    Net net;
    uint32_t me;
    ages_ab_actor sa, ca;
    uint64_t def;
    One(int32_t execution, int32_t security) : def(kMatrix + uint64_t(execution) * 4 + uint64_t(security))
    {
        me = net.add_actor(true);
        sa = net.on_server(me);
        ca = net.on_client(me);
        net.server.grant(sa, def);
        net.run(10);
        net.client.clear_events();
        net.server.clear_events();
    }
};

// A client that skips its own check is refused by the server.
void forged(One& t, int32_t execution)
{
    Side& s = t.net.server;
    ages_ab_net_msg m = {};
    m.kind = AGES_AB_MSG_TRY_ACTIVATE;
    m.actor_net_id = t.net.link->actors[t.me].net_id;
    m.grant_net_id = s.grant_of(t.sa, t.def).id;
    if (execution == AGES_AB_NETEXEC_LOCAL_PREDICTED) m.pkey.current = 50;
    const int before = g_warnings;
    CHECK(s.api->net_receive(s.ctx, s.world, NETLB_PEER, &m, 1) == AGES_OK);
    CHECK(s.active(t.sa) == 0 && g_warnings > before);
    t.net.flush();
    t.net.run(20);
    CHECK(t.net.client.active(t.ca) == 0);
}

void client_origin(int32_t execution, int32_t security)
{
    One t(execution, security);
    const ages_ab_activate_result r = t.net.client.activate(t.net.client.grant_of(t.ca, t.def));
    t.net.flush();
    const bool local = execution == AGES_AB_NETEXEC_LOCAL_ONLY || execution == AGES_AB_NETEXEC_LOCAL_PREDICTED;
    // A security policy that forbids the client is applied on the client first,
    // as the original does: nothing is predicted and nothing is sent.
    const bool allowed = may_activate(security);
    CHECK(r.result == (!allowed ? AGES_AB_ACT_FAILED_NET_POLICY
                       : local  ? AGES_AB_ACT_OK
                                : AGES_AB_ACT_PENDING_SERVER));
    t.net.run(20);
    t.net.client.drain();
    const bool server_runs = execution != AGES_AB_NETEXEC_LOCAL_ONLY && allowed;
    const bool client_runs = execution != AGES_AB_NETEXEC_SERVER_ONLY && allowed;
    CHECK(t.net.server.active(t.sa) == (server_runs ? 1u : 0u));
    CHECK(t.net.client.active(t.ca) == (client_runs ? 1u : 0u));
    CHECK(t.net.client.tags(t.ca, tag("Status.Casting")) ==
          (client_runs || (server_runs && execution == AGES_AB_NETEXEC_SERVER_ONLY) ? 1 : 0));
    CHECK(events_of(t.net.client.events, AGES_AB_EV_ABILITY_FAILED, AGES_AB_ACT_FAILED_REJECTED) == 0);
    CHECK(t.net.link->stats.try_activate == (server_runs ? 1u : 0u));
    if (!allowed) forged(t, execution);

    if (client_runs && server_runs) {
        // The client ends it; the server obeys only if security allows.
        const ages_ab_activation act = t.net.client.first_activation(t.ca);
        CHECK(t.net.client.api->abilities_end(t.net.client.ctx, t.net.client.world, &act, 1, 0) == AGES_OK);
        t.net.flush();
        t.net.run(20);
        CHECK(t.net.client.active(t.ca) == 0);
        const bool obeyed = may_terminate(security);
        CHECK(t.net.server.active(t.sa) == (obeyed ? 0u : 1u));
    }
    if (server_runs && execution != AGES_AB_NETEXEC_SERVER_ONLY && t.net.server.active(t.sa)) {
        // The server's end always reaches the owner.
        const ages_ab_activation act = t.net.server.first_activation(t.sa);
        CHECK(t.net.server.api->abilities_end(t.net.server.ctx, t.net.server.world, &act, 1, AGES_AB_END_CANCELLED) ==
              AGES_OK);
        t.net.flush();
        t.net.run(20);
        CHECK(t.net.client.active(t.ca) == 0);
    }
    t.net.healthy();
}

void server_origin(int32_t execution, int32_t security)
{
    One t(execution, security);
    const ages_ab_activate_result r = t.net.server.activate(t.net.server.grant_of(t.sa, t.def));
    t.net.flush();
    const bool server_runs = execution == AGES_AB_NETEXEC_SERVER_INITIATED || execution == AGES_AB_NETEXEC_SERVER_ONLY;
    if (!server_runs) {
        // TryActivateAbility on the server: a local-only or predicted ability of
        // a remote owner is the owner's to start, so the server asks that client
        // (ClientTryActivateAbility), and the client runs its own checks.
        CHECK(r.result == AGES_AB_ACT_PENDING_CLIENT);
        t.net.run(20);
        t.net.client.drain();
        const bool allowed = may_activate(security);
        const bool predicted = execution == AGES_AB_NETEXEC_LOCAL_PREDICTED;
        CHECK(t.net.client.active(t.ca) == (allowed ? 1u : 0u));
        CHECK(t.net.server.active(t.sa) == (allowed && predicted ? 1u : 0u));
        CHECK(t.net.link->stats.try_activate == (allowed && predicted ? 1u : 0u));
        CHECK(events_of(t.net.client.events, AGES_AB_EV_ABILITY_FAILED, AGES_AB_ACT_FAILED_REJECTED) == 0);
        if (allowed) {
            const ages_ab_activation act = t.net.client.first_activation(t.ca);
            CHECK(t.net.client.api->abilities_end(t.net.client.ctx, t.net.client.world, &act, 1, 0) == AGES_OK);
            t.net.flush();
            t.net.run(20);
            CHECK(t.net.client.active(t.ca) == 0);
            CHECK(t.net.server.active(t.sa) == (predicted && !may_terminate(security) ? 1u : 0u));
        }
        // Without remote activation the server refuses, as before.
        One u(execution, security);
        ages_ab_activate_req req = {};
        req.mode = AGES_AB_ACTIVATE_BY_GRANT;
        req.grant = u.net.server.grant_of(u.sa, u.def);
        req.flags = AGES_AB_ACTIVATE_NO_REMOTE;
        ages_ab_activate_result nr = {};
        CHECK(u.net.server.api->abilities_try_activate(u.net.server.ctx, u.net.server.world, &req, 1, &nr) == AGES_OK);
        CHECK(nr.result == AGES_AB_ACT_FAILED_NET_POLICY);
        u.net.flush();
        u.net.run(20);
        CHECK(u.net.client.active(u.ca) == 0);
        t.net.healthy();
        return;
    }
    CHECK(r.result == AGES_AB_ACT_OK);
    t.net.run(20);
    CHECK(t.net.client.active(t.ca) == (execution == AGES_AB_NETEXEC_SERVER_INITIATED ? 1u : 0u));
    {
        const ages_ab_activation act = t.net.server.first_activation(t.sa);
        CHECK(t.net.server.api->abilities_end(t.net.server.ctx, t.net.server.world, &act, 1, 0) == AGES_OK);
        t.net.flush();
        t.net.run(20);
        CHECK(t.net.client.active(t.ca) == 0);
        CHECK(t.net.client.tags(t.ca, tag("Status.Casting")) == 0);
    }
    t.net.healthy();
}

// The server grants and asks in the same frame: the request reaches the client
// before the grant does, waits for it, then runs.
void ask_before_grant()
{
    Net net;
    const uint32_t me = net.add_actor(true);
    const ages_ab_actor sa = net.on_server(me), ca = net.on_client(me);
    const uint64_t def = kMatrix + uint64_t(AGES_AB_NETEXEC_LOCAL_PREDICTED) * 4 + AGES_AB_NETSEC_CLIENT_OR_SERVER;
    net.server.grant(sa, def);
    const ages_ab_activate_result r = net.server.activate(net.server.grant_of(sa, def));
    CHECK(r.result == AGES_AB_ACT_PENDING_CLIENT);
    net.flush();
    net.run(20);
    CHECK(net.client.active(ca) == 1);
    CHECK(net.server.active(sa) == 1);
    net.healthy();
}

void violations()
{
    One t(AGES_AB_NETEXEC_LOCAL_PREDICTED, AGES_AB_NETSEC_CLIENT_OR_SERVER);
    Side& s = t.net.server;
    const ages_ab_grant g = s.grant_of(t.sa, t.def);
    ages_ab_net_msg m = {};
    m.kind = AGES_AB_MSG_TRY_ACTIVATE;
    m.actor_net_id = t.net.link->actors[t.me].net_id;
    m.grant_net_id = g.id;
    m.pkey.current = 9;
    int before = g_warnings;
    CHECK(s.api->net_receive(s.ctx, s.world, 77, &m, 1) == AGES_OK);  // not the owner
    CHECK(s.active(t.sa) == 0 && g_warnings > before);
    before = g_warnings;
    m.kind = AGES_AB_MSG_ACTIVATE_OK;  // only a server may say this
    CHECK(s.api->net_receive(s.ctx, s.world, NETLB_PEER, &m, 1) == AGES_OK);
    CHECK(s.active(t.sa) == 0 && g_warnings > before);
    before = g_warnings;
    m.kind = AGES_AB_MSG_TRY_ACTIVATE;
    m.pkey.current = 0;  // predicted ability without a key
    CHECK(s.api->net_receive(s.ctx, s.world, NETLB_PEER, &m, 1) == AGES_OK);
    CHECK(s.active(t.sa) == 0 && g_warnings > before);
    before = g_warnings;
    m.pkey.current = 12;
    CHECK(s.api->net_receive(s.ctx, s.world, NETLB_PEER, &m, 1) == AGES_OK);
    CHECK(s.active(t.sa) == 1);
    CHECK(s.api->net_receive(s.ctx, s.world, NETLB_PEER, &m, 1) == AGES_OK);  // replay
    CHECK(s.active(t.sa) == 1 && g_warnings > before);
}

}  // namespace

int main()
{
    section("ABL-C-5 policy matrix, client origin", [] {
        for (int32_t e = 0; e < 4; ++e)
            for (int32_t s = 0; s < 4; ++s) client_origin(e, s);
    });
    section("ABL-C-5 policy matrix, server origin", [] {
        for (int32_t e = 0; e < 4; ++e)
            for (int32_t s = 0; s < 4; ++s) server_origin(e, s);
    });
    section("ABL-C-5 a server asks the owner to start a local ability", ask_before_grant);
    section("ABL-C-5 violations are logged and ignored", violations);
    return g_failures ? 1 : 0;
}
