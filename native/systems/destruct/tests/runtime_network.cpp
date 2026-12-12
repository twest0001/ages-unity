// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Replication and budget: a client's replica applies the server's released
// bitmask with object_release and ends with the same released nodes and the same
// number of bodies; a replica ignores impacts; the same inputs give the same
// events; the budget caps, freezes and culls debris; object scale reaches
// shapes, mass and pieces; scale and budget survive a state round trip.
#include <math.h>

#include "destruct_test.hpp"

using namespace test;

namespace {

ages_destruct_object spawn(Fixture& f, uint64_t asset, uint32_t flags, ages_vec3 scale = {1, 1, 1})
{
    ages_destruct_object_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
    d.asset_id = asset;
    d.transform = identity();
    d.transform.scale = scale;
    d.flags = flags;
    ages_destruct_object o = {};
    CHECK(f.api->object_create(f.ctx, f.world, &d, &o) == AGES_OK);
    return o;
}

std::vector<ages_destruct_op> drain_all(Fixture& f)
{
    std::vector<ages_destruct_op> all;
    ages_destruct_op buffer[64];
    uint32_t count = 0, remaining = 0;
    do {
        CHECK(f.api->ops_drain(f.ctx, f.world, buffer, 64, &count, &remaining) == AGES_OK);
        all.insert(all.end(), buffer, buffer + count);
    } while (remaining);
    return all;
}

std::vector<ages_destruct_event> events(Fixture& f)
{
    std::vector<ages_destruct_event> all;
    ages_destruct_event buffer[64];
    uint32_t count = 0, remaining = 0;
    do {
        CHECK(f.api->events_drain(f.ctx, f.world, buffer, 64, &count, &remaining) == AGES_OK);
        all.insert(all.end(), buffer, buffer + count);
    } while (remaining);
    return all;
}

std::vector<uint32_t> bits(Fixture& f, ages_destruct_object o, int32_t kind = AGES_DESTRUCT_BITS_RELEASED)
{
    uint32_t count = 0;
    CHECK(f.api->object_node_bits(f.ctx, f.world, o, kind, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<uint32_t> words(count);
    CHECK(f.api->object_node_bits(f.ctx, f.world, o, kind, words.data(), count, &count) == AGES_OK);
    return words;
}

ages_destruct_object_info info_of(Fixture& f, ages_destruct_object o)
{
    ages_destruct_object_info info = {};
    info.size = sizeof(info);
    info.version = AGES_DESTRUCT_OBJECT_INFO_VERSION;
    CHECK(f.api->object_info(f.ctx, f.world, o, &info) == AGES_OK);
    return info;
}

ages_destruct_world_stats stats_of(Fixture& f)
{
    ages_destruct_world_stats s = {};
    CHECK(f.api->world_stats(f.ctx, f.world, &s) == AGES_OK);
    return s;
}

void strain(Fixture& f, ages_destruct_object o, uint32_t node, float value)
{
    ages_destruct_strain s = {};
    s.object = o;
    s.node = node;
    s.strain = value;
    CHECK(f.api->strain_apply(f.ctx, f.world, &s, 1) == AGES_OK);
}

ages_result release(Fixture& f, ages_destruct_object o, const std::vector<uint32_t>& nodes)
{
    ages_destruct_release_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_RELEASE_DESC_VERSION;
    d.object = o;
    d.nodes = {nodes.data(), nodes.size(), sizeof(uint32_t), 0};
    d.impulse = {0, 2, 0};
    return f.api->object_release(f.ctx, f.world, &d);
}

std::vector<uint32_t> nodes_in(const std::vector<uint32_t>& words)
{
    std::vector<uint32_t> nodes;
    for (uint32_t i = 0; i < words.size() * 32; ++i)
        if (words[i / 32] & (1u << (i % 32))) nodes.push_back(i);
    return nodes;
}

void set_budget(Fixture& f, uint32_t cap, uint32_t flags, float freeze, float min_volume)
{
    ages_destruct_budget_desc b = {};
    b.size = sizeof(b);
    b.version = AGES_DESTRUCT_BUDGET_DESC_VERSION;
    b.max_dynamic_bodies = cap;
    b.flags = flags;
    b.freeze_after_sleep = freeze;
    b.min_volume = min_volume;
    CHECK(f.api->world_set_budget(f.ctx, f.world, &b) == AGES_OK);
}

} // namespace

int main()
{
    // Server breaks node 4 of a bar of 8 (islands 1-3, 4, 5-8); with propagation a
    // second step frees its neighbours. The client applies the bitmask at once.
    {
        Fixture server, client;
        const auto bar = bar_asset(8, AGES_DESTRUCT_INDEX_NONE, 0, 1.0f);
        for (Fixture* f : {&server, &client}) {
            CHECK(f->api->asset_register(f->ctx, 1, bar.data(), bar.size()) == AGES_OK);
            f->make_world();
        }
        const ages_destruct_object so = spawn(server, 1, 0);
        const ages_destruct_object co = spawn(client, 1, AGES_DESTRUCT_OBJECT_REPLICA);
        drain_all(server);
        const auto created = drain_all(client);
        strain(server, so, 4, 400.0f);
        for (int i = 0; i < 4; ++i) server.step();
        drain_all(server);
        const auto server_events = events(server);
        const auto mask = bits(server, so);
        const auto released = nodes_in(mask);
        CHECK(released.size() >= 2);       // node 4 and what the excess freed after it
        CHECK(mask[0] & (1u << 4));

        // A replica's impacts, strain and fields break nothing.
        client.hit(created[0].body, 3, 1e6f);
        strain(client, co, 2, 1e6f);
        client.step();
        CHECK(info_of(client, co).released_count == 0);

        CHECK(release(client, co, released) == AGES_OK);
        const auto client_ops = drain_all(client);
        const auto client_events = events(client);
        CHECK(bits(client, co) == mask);
        CHECK(info_of(client, co).body_count == info_of(server, so).body_count);
        CHECK(info_of(client, co).released_count == info_of(server, so).released_count);
        uint32_t breaks = 0;
        for (const auto& e : client_events)
            if (e.kind == AGES_DESTRUCT_EVENT_BREAK) {
                ++breaks;
                CHECK(e.flags == AGES_DESTRUCT_EVENT_FORCED);
            }
        CHECK(breaks == released.size());
        uint32_t server_breaks = 0;
        for (const auto& e : server_events) server_breaks += e.kind == AGES_DESTRUCT_EVENT_BREAK;
        CHECK(server_breaks == breaks);
        // The impulse reached the released bodies: 2 / mass 1 upward.
        bool pushed = false;
        for (const auto& op : client_ops)
            if (op.kind == AGES_DESTRUCT_OP_BODY_CREATE && op.linear_velocity.y > 1.9f) pushed = true;
        CHECK(pushed);
        // Applying the same mask again changes nothing; bad nodes are refused.
        CHECK(release(client, co, released) == AGES_OK);
        CHECK(drain_all(client).empty());
        CHECK(release(client, co, {99}) == AGES_ERR_INVALID_ARG);
    }

    // The same inputs in the same order give the same events.
    {
        std::vector<ages_destruct_event> runs[2];
        for (auto& run : runs) {
            Fixture f;
            const auto bar = bar_asset(12, 0, 0, 0.7f);
            CHECK(f.api->asset_register(f.ctx, 1, bar.data(), bar.size()) == AGES_OK);
            f.make_world();
            const ages_destruct_object o = spawn(f, 1, 0);
            const auto created = drain_all(f);
            for (int i = 0; i < 6; ++i) {
                f.hit(created[0].body, 0, 150.0f + 40.0f * float(i));
                strain(f, o, uint32_t(12 - i), 90.0f + 10.0f * float(i));
                f.step();
                drain_all(f);
                const auto e = events(f);
                run.insert(run.end(), e.begin(), e.end());
            }
        }
        CHECK(!runs[0].empty() && runs[0].size() == runs[1].size());
        for (size_t i = 0; i < runs[0].size() && i < runs[1].size(); ++i)
            CHECK(memcmp(&runs[0][i], &runs[1][i], sizeof(ages_destruct_event)) == 0);
    }

    // Budget: a cap of 3 dynamic debris bodies, oldest removed first.
    {
        Fixture f;
        const auto bar = bar_asset(8);
        CHECK(f.api->asset_register(f.ctx, 1, bar.data(), bar.size()) == AGES_OK);
        f.make_world();
        set_budget(f, 3, 0, 0.0f, 0.0f);
        const ages_destruct_object o = spawn(f, 1, 0);
        drain_all(f);
        for (uint32_t n = 1; n <= 8; ++n) strain(f, o, n, 1000.0f);
        f.step();
        drain_all(f);
        const auto st = stats_of(f);
        CHECK(st.dynamic_bodies <= 3);
        CHECK(st.culled_total >= 5);
        CHECK(nodes_in(bits(f, o, AGES_DESTRUCT_BITS_REMOVED)).size() >= 5);
    }
    // Budget: sleepers freeze; small sleepers are culled.
    {
        Fixture f;
        const auto bar = bar_asset(4);
        CHECK(f.api->asset_register(f.ctx, 1, bar.data(), bar.size()) == AGES_OK);
        f.make_world();
        set_budget(f, 0, 0, 0.5f, 0.0f);
        const ages_destruct_object o = spawn(f, 1, 0);
        drain_all(f);
        for (uint32_t n = 1; n <= 4; ++n) strain(f, o, n, 1000.0f);
        f.step();
        const auto ops = drain_all(f);
        std::vector<ages_destruct_body_state> states;
        for (const auto& op : ops)
            if (op.kind == AGES_DESTRUCT_OP_BODY_CREATE) {
                ages_destruct_body_state s = {};
                s.body = op.body;
                s.transform = identity();
                s.flags = AGES_DESTRUCT_STATE_SLEEPING;
                states.push_back(s);
            }
        CHECK(states.size() == 4);
        for (int i = 0; i < 40; ++i) {
            CHECK(f.api->bodies_set_state(f.ctx, f.world, states.data(), uint32_t(states.size())) == AGES_OK);
            f.step();
        }
        uint32_t to_static = 0;
        for (const auto& op : drain_all(f))
            if (op.kind == AGES_DESTRUCT_OP_BODY_SET_TYPE && op.type == AGES_DESTRUCT_BODY_STATIC) ++to_static;
        CHECK(to_static == 4);
        CHECK(stats_of(f).frozen_bodies == 4 && stats_of(f).dynamic_bodies == 0);

        set_budget(f, 0, 0, 0.0f, 2.0f); // every piece has volume 1
        const ages_destruct_object o2 = spawn(f, 1, 0);
        drain_all(f);
        for (uint32_t n = 1; n <= 4; ++n) strain(f, o2, n, 1000.0f);
        f.step();
        std::vector<ages_destruct_body_state> s2;
        for (const auto& op : drain_all(f))
            if (op.kind == AGES_DESTRUCT_OP_BODY_CREATE) {
                ages_destruct_body_state s = {};
                s.body = op.body;
                s.transform = identity();
                s.flags = AGES_DESTRUCT_STATE_SLEEPING;
                s2.push_back(s);
            }
        CHECK(f.api->bodies_set_state(f.ctx, f.world, s2.data(), uint32_t(s2.size())) == AGES_OK);
        f.step();
        CHECK(nodes_in(bits(f, o2, AGES_DESTRUCT_BITS_REMOVED)).size() == 4);
        events(f);
    }

    // Scale: shapes, mass and piece transforms carry it; a state round trip keeps
    // scale and budget (ids survive a reload).
    {
        std::vector<uint8_t> state;
        const auto bar = bar_asset(4);
        ages_destruct_world saved_world = {};
        ages_destruct_object saved_object = {};
        std::vector<uint32_t> saved_bits;
        uint32_t saved_bodies = 0;
        {
            Fixture f;
            CHECK(f.api->asset_register(f.ctx, 1, bar.data(), bar.size()) == AGES_OK);
            f.make_world();
            set_budget(f, 7, 0, 3.0f, 0.0f);
            const ages_destruct_object o = spawn(f, 1, 0, {2.0f, 1.0f, 0.5f});
            const auto ops = drain_all(f);
            CHECK(ops.size() == 1 && fabs(ops[0].mass - 4.0f) < 1e-5f); // 4 pieces of 1 kg, volume x1
            ages_destruct_body_shape shapes[4];
            uint32_t count = 0;
            CHECK(f.api->body_shapes(f.ctx, f.world, ops[0].body, shapes, 4, &count) == AGES_OK && count == 4);
            CHECK(fabs(shapes[1].local.pos.x - 3.0f) < 1e-6f && shapes[1].local.scale.x == 2.0f && shapes[1].local.scale.z == 0.5f);
            ages_transform out[5];
            const uint32_t first = 0;
            ages_destruct_pieces_batch batch = {};
            batch.world = f.world;
            batch.objects = {&o, 1, sizeof(o), 0};
            batch.first_slot = {&first, 1, sizeof(first), 0};
            batch.out = {out, 5, sizeof(ages_transform), 0};
            CHECK(f.api->pieces_write_range(f.ctx, &batch, 0, 1) == AGES_OK);
            CHECK(out[2].scale.x == 2.0f && out[2].scale.y == 1.0f && out[2].scale.z == 0.5f);
            // Strain by radius finds node 2 (rest x 1.5) at its scaled place, x 3.
            ages_destruct_strain s = {};
            s.object = o;
            s.node = AGES_DESTRUCT_INDEX_NONE;
            s.position = {3.0f, 0.0f, 0.0f};
            s.radius = 0.1f;
            s.strain = 1000.0f;
            CHECK(f.api->strain_apply(f.ctx, f.world, &s, 1) == AGES_OK);
            f.step();
            drain_all(f);
            saved_bits = bits(f, o);
            CHECK(saved_bits[0] == (1u << 2));
            saved_world = f.world;
            saved_object = o;
            saved_bodies = info_of(f, o).body_count;
            ages_writer w = {&state, write_vector};
            CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
        }
        {
            Fixture f;
            CHECK(f.api->asset_register(f.ctx, 1, bar.data(), bar.size()) == AGES_OK);
            CHECK(f.desc->state_load(f.ctx, state.data(), state.size()) == AGES_OK);
            f.world = saved_world;
            CHECK(bits(f, saved_object) == saved_bits);
            CHECK(info_of(f, saved_object).body_count == saved_bodies);
            ages_transform out[5];
            const uint32_t first = 0;
            ages_destruct_pieces_batch batch = {};
            batch.world = f.world;
            batch.objects = {&saved_object, 1, sizeof(saved_object), 0};
            batch.first_slot = {&first, 1, sizeof(first), 0};
            batch.out = {out, 5, sizeof(ages_transform), 0};
            CHECK(f.api->pieces_write_range(f.ctx, &batch, 0, 1) == AGES_OK);
            CHECK(out[1].scale.x == 2.0f && out[1].scale.z == 0.5f);
            // The budget came back: a second save is byte-identical.
            std::vector<uint8_t> again;
            ages_writer w = {&again, write_vector};
            CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
            CHECK(again == state);
        }
    }
    return finish("runtime_network");
}
