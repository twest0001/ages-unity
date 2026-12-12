// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Debris pose sync, host to two clients: the host breaks a bar and its debris
// moves; each client replays the released bits, then applies the host's
// object_poses with object_set_poses. Every piece transform on both clients
// then matches the host, a moved body queues BODY_SET_TRANSFORM, the same poses
// again queue nothing, a static pose freezes a client body, and a pose for a
// node no client body holds yet is skipped.
#include <math.h>

#include "destruct_test.hpp"

using namespace test;

namespace {

ages_destruct_object spawn(Fixture& f, uint64_t asset, uint32_t flags)
{
    ages_destruct_object_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
    d.asset_id = asset;
    d.transform = identity();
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
    ages_destruct_event events[64];
    do {
        CHECK(f.api->events_drain(f.ctx, f.world, events, 64, &count, &remaining) == AGES_OK);
    } while (remaining);
    return all;
}

std::vector<uint32_t> released_nodes(Fixture& f, ages_destruct_object o)
{
    uint32_t count = 0;
    CHECK(f.api->object_node_bits(f.ctx, f.world, o, AGES_DESTRUCT_BITS_RELEASED, nullptr, 0, &count) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<uint32_t> words(count);
    CHECK(f.api->object_node_bits(f.ctx, f.world, o, AGES_DESTRUCT_BITS_RELEASED, words.data(), count, &count) == AGES_OK);
    std::vector<uint32_t> nodes;
    for (uint32_t i = 0; i < words.size() * 32; ++i)
        if (words[i / 32] & (1u << (i % 32))) nodes.push_back(i);
    return nodes;
}

std::vector<ages_destruct_pose> poses_of(Fixture& f, ages_destruct_object o)
{
    uint32_t count = 0;
    CHECK(f.api->object_poses(f.ctx, f.world, o, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL || count == 0);
    std::vector<ages_destruct_pose> poses(count);
    CHECK(f.api->object_poses(f.ctx, f.world, o, poses.data(), count, &count) == AGES_OK);
    return poses;
}

std::vector<ages_transform> pieces(Fixture& f, ages_destruct_object o, uint32_t node_count)
{
    std::vector<ages_transform> out(node_count);
    const uint32_t first = 0;
    ages_destruct_pieces_batch batch = {};
    batch.world = f.world;
    batch.objects = {&o, 1, sizeof(o), 0};
    batch.first_slot = {&first, 1, sizeof(first), 0};
    batch.out = {out.data(), node_count, sizeof(ages_transform), 0};
    CHECK(f.api->pieces_write_range(f.ctx, &batch, 0, 1) == AGES_OK);
    return out;
}

bool near(float a, float b) { return fabsf(a - b) < 1e-4f; }

bool same(const ages_transform& a, const ages_transform& b)
{
    const float dot = a.rot.x * b.rot.x + a.rot.y * b.rot.y + a.rot.z * b.rot.z + a.rot.w * b.rot.w; // AGES-AXIS-OK: quaternion dot
    return near(a.pos.x, b.pos.x) && near(a.pos.y, b.pos.y) && near(a.pos.z, b.pos.z) && fabsf(fabsf(dot) - 1.0f) < 1e-5f; // AGES-AXIS-OK: compare
}

} // namespace

void run()
{
    const uint32_t kPieces = 8, kNodes = kPieces + 1;
    const auto bar = bar_asset(kPieces);
    Fixture host, a, b;
    Fixture* clients[2] = {&a, &b};
    for (Fixture* f : {&host, &a, &b}) {
        CHECK(f->api->asset_register(f->ctx, 1, bar.data(), bar.size()) == AGES_OK);
        f->make_world();
    }
    const ages_destruct_object ho = spawn(host, 1, 0);
    ages_destruct_object co[2];
    for (int c = 0; c < 2; ++c) co[c] = spawn(*clients[c], 1, AGES_DESTRUCT_OBJECT_REPLICA);
    drain_all(host);
    for (Fixture* f : clients) drain_all(*f);

    // The host breaks nodes 3 and 6 free; its physics moves and spins each body.
    for (uint32_t node : {3u, 6u}) {
        ages_destruct_strain s = {};
        s.object = ho;
        s.node = node;
        s.strain = 1000.0f;
        CHECK(host.api->strain_apply(host.ctx, host.world, &s, 1) == AGES_OK);
    }
    host.step();
    std::vector<ages_destruct_body_state> states;
    for (const auto& op : drain_all(host))
        if (op.kind == AGES_DESTRUCT_OP_BODY_CREATE) {
            ages_destruct_body_state s = {};
            s.body = op.body;
            s.transform = op.transform;
            states.push_back(s);
        }
    CHECK(states.size() == 4); // 3, 6 and the islands 4-5 and 7-8; 1-2 stays in the first body
    float t = 0.0f;
    for (int frame = 0; frame < 10; ++frame) {
        t += 1.0f / 60.0f;
        for (size_t i = 0; i < states.size(); ++i) {
            auto& s = states[i];
            const float angle = (1.0f + float(i)) * t;
            s.transform.rot = {0.0f, sinf(angle * 0.5f), 0.0f, cosf(angle * 0.5f)};
            s.transform.pos.y = -4.9f * t * t;
            s.transform.pos.z = 0.7f * float(i + 1) * t;
            s.linear_velocity = {0.0f, -9.8f * t, 0.7f * float(i + 1)};
            s.angular_velocity = {0.0f, 1.0f + float(i), 0.0f};
        }
        CHECK(host.api->bodies_set_state(host.ctx, host.world, states.data(), uint32_t(states.size())) == AGES_OK);
        host.step();
        drain_all(host);
    }
    const auto released = released_nodes(host, ho);
    const auto poses = poses_of(host, ho);
    CHECK(poses.size() == 5);
    const auto want = pieces(host, ho, kNodes);

    for (int c = 0; c < 2; ++c) {
        Fixture& f = *clients[c];
        // Before the bits arrive node 3 is inside the whole bar: nothing moves.
        ages_destruct_pose early = {};
        for (const auto& p : poses)
            if (p.node == 3) early = p;
        uint32_t applied = 99;
        CHECK(f.api->object_set_poses(f.ctx, f.world, co[c], &early, 1, &applied) == AGES_OK && applied == 0);
        CHECK(drain_all(f).empty());

        ages_destruct_release_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_DESTRUCT_RELEASE_DESC_VERSION;
        d.object = co[c];
        d.nodes = {released.data(), released.size(), sizeof(uint32_t), 0};
        CHECK(f.api->object_release(f.ctx, f.world, &d) == AGES_OK);
        drain_all(f);

        CHECK(f.api->object_set_poses(f.ctx, f.world, co[c], poses.data(), uint32_t(poses.size()), &applied) == AGES_OK);
        CHECK(applied == 5);
        uint32_t moved = 0;
        for (const auto& op : drain_all(f))
            if (op.kind == AGES_DESTRUCT_OP_BODY_SET_TRANSFORM) {
                ++moved;
                CHECK(fabsf(op.linear_velocity.y + 9.8f * t) < 1e-3f);
            }
        CHECK(moved == 4); // 1-2 did not move
        const auto got = pieces(f, co[c], kNodes);
        for (uint32_t k = 0; k < kNodes; ++k) CHECK(same(got[k], want[k]));

        // The same poses again: nothing to do.
        CHECK(f.api->object_set_poses(f.ctx, f.world, co[c], poses.data(), uint32_t(poses.size()), &applied) == AGES_OK);
        CHECK(drain_all(f).empty());
    }

    // The host froze a piece: the clients freeze theirs.
    {
        auto frozen = poses;
        for (auto& p : frozen)
            if (p.node == 6) p.type = AGES_DESTRUCT_BODY_STATIC;
        for (int c = 0; c < 2; ++c) {
            Fixture& f = *clients[c];
            CHECK(f.api->object_set_poses(f.ctx, f.world, co[c], frozen.data(), uint32_t(frozen.size()), nullptr) == AGES_OK);
            uint32_t to_static = 0, moved = 0;
            for (const auto& op : drain_all(f)) {
                to_static += op.kind == AGES_DESTRUCT_OP_BODY_SET_TYPE && op.type == AGES_DESTRUCT_BODY_STATIC;
                moved += op.kind == AGES_DESTRUCT_OP_BODY_SET_TRANSFORM; // its velocity drops to zero
            }
            CHECK(to_static == 1 && moved == 1);
            ages_destruct_world_stats st = {};
            CHECK(f.api->world_stats(f.ctx, f.world, &st) == AGES_OK && st.frozen_bodies == 1);
        }
    }

    // Bad poses are refused; the good ones in the same call still apply.
    {
        auto bad = poses;
        bad[0].node = 99;
        bad[1].rotation = {0.0f, 0.0f, 0.0f, 0.0f};
        bad[2].position.x = NAN;
        uint32_t applied = 7;
        CHECK(a.api->object_set_poses(a.ctx, a.world, co[0], bad.data(), 3, &applied) == AGES_ERR_INVALID_ARG && applied == 0);
        ages_destruct_object gone = {12345};
        CHECK(a.api->object_set_poses(a.ctx, a.world, gone, poses.data(), 1, nullptr) == AGES_ERR_INVALID_HANDLE);
        CHECK(a.api->object_set_poses(a.ctx, a.world, co[0], nullptr, 1, nullptr) == AGES_ERR_INVALID_ARG);
    }
}

int main()
{
    run();
    return finish("runtime_sync");
}
