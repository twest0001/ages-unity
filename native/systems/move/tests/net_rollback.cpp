// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reconciliation: the earliest diverged tick wins, every character rolls back,
// and re-simulating from the server's states gives the server's states bit for
// bit. A networked context also survives a save and load byte for byte.
#include "net_common.hpp"

#include <string.h>

#include "ages/epic/ages_move_defs.h"

using namespace netrig;

namespace {

constexpr int kTicks = 45;

struct Session {
    Net net;
    Peer server, client;
    // Per server tick, after it: owner packets and states.
    std::vector<Bytes> owner[2];
    std::vector<ages_move_sync_state> truth[2];

    // The server hears each input at once, so its tick t uses the client's t - 1.
    void run(bool mispredict)
    {
        server = net.make({AGES_MOVE_ROLE_AUTHORITY, AGES_MOVE_ROLE_AUTHORITY, AGES_MOVE_ROLE_AUTHORITY});
        client = net.make({AGES_MOVE_ROLE_AUTONOMOUS, AGES_MOVE_ROLE_AUTONOMOUS, AGES_MOVE_ROLE_AUTONOMOUS});
        for (int t = 0; t < kTicks; ++t) {
            for (size_t i = 0; i < 3; ++i)
                net.drive(client, i, t < 5 ? 0.0f : (i == 1 ? -1.0f : 1.0f), (t / 12) % 2 ? 0.5f : 0.0f);
            net.step(client);
            for (size_t i = 0; i < 3; ++i) CHECK(net.receive(server, i, net.pack_inputs(client, i)) == AGES_OK);
            if (mispredict && t == 10) launch(0);
            net.step(server);
            if (mispredict && t == 20) shove(1);
            for (size_t i = 0; i < 2; ++i) {
                owner[i].push_back(net.pack_state(server, i, t, AGES_MOVE_NET_OWNER));
                truth[i].push_back(net.state(server, i));
            }
        }
    }
    // A layered move the client never hears of except through the state.
    void launch(size_t i)
    {
        ages_move_linear_velocity_params p = {};
        p.size = sizeof(p);
        p.version = 1;
        p.common.duration = 1.0f;
        p.common.mix_mode = AGES_MOVE_MIX_ADDITIVE_VELOCITY;
        const ages_vec3 r = test::host()->space->right;
        p.velocity = ages_vec3{r.x, r.y, r.z};
        ages_move_command c = {};
        c.character = server.characters[i];
        c.tick = AGES_MOVE_NO_TICK;
        c.type = AGES_MOVE_CMD_LAYERED_MOVE;
        c.kind = AGES_MOVE_LAYERED_LINEAR_VELOCITY;
        c.params = &p;
        CHECK(api()->commands_queue(net.ctx, &c, 1, nullptr) == AGES_OK);
    }
    void shove(size_t i)
    {
        ages_move_sync_state s = net.state(server, i);
        const ages_vec3 r = test::host()->space->right;
        s.position.x += r.x * 0.2f;
        s.position.y += r.y * 0.2f;
        s.position.z += r.z * 0.2f;
        CHECK(api()->character_set_state(net.ctx, server.characters[i], &s) == AGES_OK);
    }
};

void same_answers_same_states()
{
    Session s;
    s.run(false);
    std::vector<ages_move_sync_state> before;
    for (int64_t t = 20; t < kTicks; ++t)
        for (size_t i = 0; i < 3; ++i) before.push_back(s.net.past(s.client, i, t));
    s.net.resimulate(s.client, 20);
    size_t k = 0;
    for (int64_t t = 20; t < kTicks; ++t)
        for (size_t i = 0; i < 3; ++i) CHECK(same_state(before[k++], s.net.past(s.client, i, t)));
    // And with no mispredict the server agrees: no rollback asked for.
    int64_t resim = 0;
    CHECK(s.net.receive(s.client, 0, s.owner[0][30], &resim) == AGES_OK);
    CHECK(resim == AGES_MOVE_NO_TICK);
    for (int64_t t = 6; t < kTicks; ++t) CHECK(same_state(s.truth[0][size_t(t)], s.net.past(s.client, 0, t - 1)));
}

void earliest_wins_and_all_roll_back()
{
    Session s;
    s.run(true);
    // Character 0's state is from server tick 38, character 1's from 26: one batch.
    ages_move_net_packet packets[2] = {};
    packets[0].character = s.client.characters[0];
    packets[0].data = s.owner[0][38].data();
    packets[0].size = uint32_t(s.owner[0][38].size());
    packets[1].character = s.client.characters[1];
    packets[1].data = s.owner[1][26].data();
    packets[1].size = uint32_t(s.owner[1][26].size());
    int64_t resim = 0;
    CHECK(api()->net_receive(s.net.ctx, s.client.world, packets, 2, &resim) == AGES_OK);
    CHECK(resim == 26);  // consumed 25, so tick 26 starts from server tick 26's state
    ages_move_world_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_MOVE_WORLD_STATS_VERSION;
    CHECK(api()->world_stats(s.net.ctx, s.client.world, &stats) == AGES_OK);
    CHECK(stats.corrections == 2);

    const std::vector<ages_move_event> events = s.net.resimulate(s.client, resim);
    for (const ages_move_event& e : events) CHECK(e.flags & AGES_MOVE_EVENTF_RESIM);
    uint32_t corrected = 0;
    for (const ages_move_event& e : events) corrected += e.kind == AGES_MOVE_EVENT_CORRECTED;
    CHECK(corrected == 2);

    // Server tick S used input S - 1: every tick simulated from an injected
    // state ends bit for bit where the server's did.
    for (int64_t t = 27; t < kTicks; ++t) CHECK(same_state(s.truth[1][size_t(t)], s.net.past(s.client, 1, t - 1)));
    for (int64_t t = 39; t < kTicks; ++t) CHECK(same_state(s.truth[0][size_t(t)], s.net.past(s.client, 0, t - 1)));
    // Character 2 had no state: it rolled back and came to the same place.
    CHECK(same_state(s.net.state(s.client, 2), s.net.past(s.client, 2, kTicks - 1)));
}

void save_load()
{
    Session s;
    s.run(true);
    int64_t resim = 0;
    CHECK(s.net.receive(s.client, 0, s.owner[0][38], &resim) == AGES_OK);
    CHECK(resim != AGES_MOVE_NO_TICK);
    const Bytes saved = test::save_state(rig::desc(), s.net.ctx);
    Net copy;
    CHECK(rig::desc()->state_load(copy.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(test::save_state(rig::desc(), copy.ctx) == saved);
    // The pending rollback travels with the state.
    Peer client = s.client;
    copy.resimulate(client, resim);
    s.net.resimulate(s.client, resim);
    CHECK(same_state(copy.state(client, 0), s.net.state(s.client, 0)));
    CHECK(test::save_state(rig::desc(), copy.ctx) == test::save_state(rig::desc(), s.net.ctx));
}

}  // namespace

int main()
{
    test::section("ages_move_net_rollback same answers", same_answers_same_states);
    test::section("ages_move_net_rollback earliest wins", earliest_wins_and_all_roll_back);
    test::section("ages_move_net_rollback save and load", save_load);
    return test::g_failures ? 1 : 0;
}
