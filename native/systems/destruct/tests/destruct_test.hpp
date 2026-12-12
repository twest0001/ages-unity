// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the destruct tests: a leak-counting host, checks, hand-written asset
// blobs (so runtime tests do not depend on the fracture code) and a fixture.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_destruct.h"
#include "ages/core/blob.hpp"
#include "destruct_asset_format.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                               \
        }                                                                     \
    } while (0)

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

struct Host {
    ages_space space = {};
    ages_host_api api = {};
    Host()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;
};

inline ages_transform identity()
{
    ages_transform t = {};
    t.rot.w = 1.0f;
    t.scale = {1, 1, 1};
    return t;
}

// A root with `pieces` unit leaves in a row, each connected to the next. The
// threshold is 100 and nothing propagates. `anchored_piece` < pieces anchors one.
// With removal_flags, pieces shrink away in 0.1 s without waiting first. A
// break_factor above 0 turns propagation on.
inline std::vector<uint8_t> bar_asset(uint32_t pieces, uint32_t anchored_piece = AGES_DESTRUCT_INDEX_NONE,
                                      uint32_t removal_flags = 0, float break_factor = 0.0f)
{
    ages_destruct_cook_desc s = {};
    s.size = sizeof(s);
    s.version = AGES_DESTRUCT_COOK_DESC_VERSION;
    s.damage_model = AGES_DESTRUCT_DAMAGE_THRESHOLD;
    s.threshold_count = 1;
    s.thresholds[0] = 100.0f;
    s.removal_flags = removal_flags;
    s.break_factor = break_factor;
    if (break_factor > 0.0f) s.flags = AGES_DESTRUCT_COOK_PROPAGATION;
    s.removal_duration[0] = s.removal_duration[1] = 0.1f;

    std::vector<ages_destruct_node> nodes(pieces + 1);
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        ages_destruct_node& n = nodes[i];
        n = {};
        n.parent = i ? 0u : AGES_DESTRUCT_INDEX_NONE;
        n.first_child = i ? 0u : 1u;
        n.child_count = i ? 0u : pieces;
        n.level = i ? 1u : 0u;
        n.flags = i ? AGES_DESTRUCT_NODE_LEAF : 0u;
        if (i && i - 1 == anchored_piece) n.flags |= AGES_DESTRUCT_NODE_ANCHORED;
        n.rest = identity();
        n.rest.pos.x = i ? float(i - 1) + 0.5f : float(pieces) * 0.5f;
        n.bounds_min = {n.rest.pos.x - 0.5f, -0.5f, -0.5f};
        n.bounds_max = {n.rest.pos.x + 0.5f, 0.5f, 0.5f};
        n.volume = n.mass = i ? 1.0f : float(pieces);
        n.diameter = 1.75f;
    }
    std::vector<ages_destruct_edge> edges;
    for (uint32_t i = 1; i + 1 <= pieces && i < pieces; ++i) edges.push_back({i, i + 1, 1.0f, 0});

    ages_destruct_asset_header h = {};
    h.magic = AGES_DESTRUCT_ASSET_MAGIC;
    h.version = AGES_DESTRUCT_ASSET_VERSION;
    h.node_count = uint32_t(nodes.size());
    h.edge_count = uint32_t(edges.size());
    h.meters_per_unit = 1.0f;
    h.settings_offset = sizeof(h);
    h.nodes_offset = h.settings_offset + sizeof(s);
    h.edges_offset = h.nodes_offset + nodes.size() * sizeof(ages_destruct_node);
    h.hull_offset = h.edges_offset + edges.size() * sizeof(ages_destruct_edge);
    h.total_size = h.hull_offset;

    std::vector<uint8_t> blob(size_t(h.total_size), 0);
    memcpy(blob.data() + h.settings_offset, &s, sizeof(s));
    memcpy(blob.data() + h.nodes_offset, nodes.data(), nodes.size() * sizeof(ages_destruct_node));
    if (!edges.empty()) memcpy(blob.data() + h.edges_offset, edges.data(), edges.size() * sizeof(ages_destruct_edge));
    const uint8_t* body = blob.data() + sizeof(h);
    const uint64_t body_size = h.total_size - sizeof(h);
    h.crc32 = ages::crc32(body, body_size);
    h.content_hash = 14695981039346656037ull;
    for (uint64_t i = 0; i < body_size; ++i) h.content_hash = (h.content_hash ^ body[i]) * 1099511628211ull;
    memcpy(blob.data(), &h, sizeof(h));
    return blob;
}

inline ages_result AGES_CALL write_vector(void* user, const void* data, uint64_t size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

// One plugin context with a world.
struct Fixture {
    Host host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    ages_plugin_ctx* ctx = nullptr;
    const ages_destruct_api* api = nullptr;
    ages_destruct_world world = {};

    Fixture()
    {
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_destruct_api*>(desc->api);
    }
    ~Fixture() { desc->shutdown(ctx); }

    void make_world()
    {
        ages_destruct_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_DESTRUCT_WORLD_DESC_VERSION;
        CHECK(api->world_create(ctx, &d, &world) == AGES_OK);
    }
    ages_destruct_object spawn(uint64_t asset_id)
    {
        ages_destruct_object_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
        d.asset_id = asset_id;
        d.transform = identity();
        ages_destruct_object o = {};
        CHECK(api->object_create(ctx, world, &d, &o) == AGES_OK);
        return o;
    }
    std::vector<ages_destruct_op> ops()
    {
        ages_destruct_op buffer[64];
        uint32_t count = 0, remaining = 0;
        CHECK(api->ops_drain(ctx, world, buffer, 64, &count, &remaining) == AGES_OK);
        CHECK(remaining == 0);
        return std::vector<ages_destruct_op>(buffer, buffer + count);
    }
    void step()
    {
        ages_destruct_step_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_DESTRUCT_STEP_DESC_VERSION;
        d.dt = 1.0f / 60.0f;
        CHECK(api->step(ctx, world, &d) == AGES_OK);
    }
    void hit(ages_destruct_body body, uint32_t shape, float impulse)
    {
        ages_destruct_contact c = {};
        c.body = body;
        c.shape = shape;
        c.impulse = impulse;
        c.position = {float(shape) + 0.5f, 0.5f, 0};
        CHECK(api->contacts_add(ctx, world, &c, 1) == AGES_OK);
    }
};

inline int finish(const char* name)
{
    CHECK(g_live == 0);
    printf("%s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", name);
    return g_failures ? 1 : 0;
}

} // namespace test
