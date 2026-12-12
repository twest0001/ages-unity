// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the net tests: networked worlds on a flat floor in one context.
#pragma once

#include "core_common.hpp"

namespace netrig {

using rig::api;
using test::Bytes;

constexpr uint32_t kHistory = 64;

struct Peer {
    ages_move_world world = {0};
    std::vector<ages_move_character> characters;
    int64_t tick = 0;  // the next one to run
};

struct Net {
    ages_plugin_ctx* ctx = nullptr;
    toy_world toy;

    Net()
    {
        CHECK(rig::desc()->init(test::host(), &ctx) == AGES_OK);
        toy_init(&toy, test::host()->space);
        toy_add_box(&toy, 0, -0.5, 0, 60, 0.5, 60, 0);
        CHECK(rig::add_set(ctx, rig::kSet, rig::cook_set(ctx)) == AGES_OK);
    }
    ~Net() { rig::desc()->shutdown(ctx); }
    Net(const Net&) = delete;
    Net& operator=(const Net&) = delete;

    // One character per role, four metres apart.
    Peer make(const std::vector<int32_t>& roles)
    {
        Peer p;
        ages_move_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_MOVE_WORLD_DESC_VERSION;
        d.tick_seconds = 1.0 / 60.0;
        d.flags = AGES_MOVE_WORLD_NETWORKED;
        d.history_capacity = kHistory;
        d.speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
        CHECK(api()->world_create(ctx, &d, &p.world) == AGES_OK);
        for (size_t i = 0; i < roles.size(); ++i) {
            ages_move_character_desc c = rig::Rig::character_desc(toy, double(i) * 4.0, 0.0, 0.0);
            c.role = roles[i];
            c.start_mode = ages_name_id("walking");
            ages_move_character h = {0};
            CHECK(api()->character_create(ctx, p.world, &c, &h) == AGES_OK);
            p.characters.push_back(h);
        }
        return p;
    }

    void drive(Peer& p, size_t i, float forward, float right = 0.0f, uint32_t flags = 0)
    {
        const ages_space& s = *test::host()->space;
        ages_move_input_write w = {};
        w.character = p.characters[i];
        w.tick = AGES_MOVE_NO_TICK;
        w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
        w.input.move_input = ages_vec3{s.forward.x * forward + s.right.x * right,
                                       s.forward.y * forward + s.right.y * right,
                                       s.forward.z * forward + s.right.z * right};
        w.input.orientation_intent = w.input.move_input;
        w.input.control_rotation.w = 1.0f;
        w.input.root_motion_rotation.w = 1.0f;
        w.input.flags = flags;
        CHECK(api()->inputs_write(ctx, &w, 1) == AGES_OK);
    }

    std::vector<ages_move_event> run(Peer& p, int64_t tick, uint32_t flags = 0)
    {
        uint32_t n = 0;
        CHECK(api()->tick_begin(ctx, p.world, tick, flags, &n) == AGES_OK);
        std::vector<ages_move_query> q(n * AGES_MOVE_MAX_QUERIES_PER_ROUND + 1);
        std::vector<ages_move_query_result> r(q.size());
        for (uint32_t round = 0; round < AGES_MOVE_MAX_QUERY_ROUNDS; ++round) {
            const ages_view v = {q.data(), q.size(), sizeof(ages_move_query), 0};
            const ages_move_step_packet step = {p.world, round, 0, &v};
            uint32_t total = 0;
            CHECK(api()->step_range(ctx, &step, 0, n, &total) == AGES_OK);
            if (!total) break;
            for (uint32_t i = 0; i < total; ++i) toy_query(&toy, &q[i], &r[i]);
            const ages_cview qs = {q.data(), total, sizeof(ages_move_query), 0};
            const ages_cview rs = {r.data(), total, sizeof(ages_move_query_result), 0};
            const ages_move_resolve_packet resolve = {p.world, &qs, &rs};
            CHECK(api()->resolve_range(ctx, &resolve, 0, total) == AGES_OK);
        }
        std::vector<ages_move_event> events(n * AGES_MOVE_MAX_EVENTS_PER_TICK + 1);
        const ages_view v = {events.data(), events.size(), sizeof(ages_move_event), 0};
        uint32_t count = 0;
        CHECK(api()->tick_end(ctx, p.world, &v, &count) == AGES_OK);
        events.resize(count);
        if (!(flags & AGES_MOVE_TICK_RESIM)) p.tick = tick + 1;
        return events;
    }
    std::vector<ages_move_event> step(Peer& p) { return run(p, p.tick); }
    // Runs the rollback the receive asked for, up to the last tick.
    std::vector<ages_move_event> resimulate(Peer& p, int64_t from)
    {
        std::vector<ages_move_event> all;
        CHECK(api()->resim_begin(ctx, p.world, from) == AGES_OK);
        for (int64_t t = from; t < p.tick; ++t) {
            const std::vector<ages_move_event> events = run(p, t, AGES_MOVE_TICK_RESIM);
            all.insert(all.end(), events.begin(), events.end());
        }
        return all;
    }

    Bytes pack_inputs(const Peer& p, size_t i, uint32_t count = 6)
    {
        uint8_t bytes[AGES_MOVE_NET_MAX_INPUT_BYTES];
        const ages_view v = {bytes, sizeof(bytes), 1, 0};
        uint32_t size = 0;
        CHECK(api()->net_pack_inputs(ctx, p.characters[i], count, &v, &size) == AGES_OK);
        return Bytes(bytes, bytes + size);
    }
    Bytes pack_state(const Peer& p, size_t i, int64_t tick, int32_t audience)
    {
        uint8_t bytes[4096];
        const ages_view v = {bytes, sizeof(bytes), 1, 0};
        uint32_t size = 0;
        const ages_result packed = api()->net_pack_state(ctx, p.characters[i], tick, audience, &v, &size);
        if (packed != AGES_OK) printf("  net_pack_state(%zu, tick %lld, %d): %d, size %u\n", i, static_cast<long long>(tick), audience, int(packed), size);
        CHECK(packed == AGES_OK);
        return Bytes(bytes, bytes + size);
    }
    ages_result receive(Peer& p, size_t i, const Bytes& bytes, int64_t* resim = nullptr)
    {
        ages_move_net_packet packet = {};
        packet.character = p.characters[i];
        packet.data = bytes.data();
        packet.size = uint32_t(bytes.size());
        int64_t from = 0;
        const ages_result r = api()->net_receive(ctx, p.world, &packet, 1, &from);
        if (resim) *resim = from;
        return r;
    }
    ages_move_sync_state state(const Peer& p, size_t i)
    {
        std::vector<ages_move_sync_state> s(p.characters.size());
        const ages_view v = {s.data(), s.size(), sizeof(ages_move_sync_state), 0};
        CHECK(api()->sync_states(ctx, p.world, &v) == AGES_OK);
        return s[i];
    }
    ages_move_sync_state past(const Peer& p, size_t i, int64_t tick)
    {
        ages_move_sync_state s = {};
        CHECK(api()->history_read(ctx, p.characters[i], tick, &s) == AGES_OK);
        return s;
    }
};

inline bool same_state(const ages_move_sync_state& a, const ages_move_sync_state& b)
{
    return memcmp(&a, &b, sizeof(a)) == 0;
}

}  // namespace netrig
