// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the crowd tests: a counting host in either space, a street builder
// and the library behind one object. Public header only.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_crowd.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("AGES-FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);       \
            exit(1);                                                       \
        }                                                                  \
    } while (0)

namespace crowdtest {

inline long g_live = 0;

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

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

// Scenes are written in metres as (x = right, y = up, z = forward) and mapped
// into the host space under test.
struct Space {
    ages_space s;
    ages_vec3 map(float x, float y, float z) const
    {
        const float u = 1.0f / s.meters_per_unit;
        const ages_vec3 r = { (s.right.x * x + s.up.x * y + s.forward.x * z) * u,
                              (s.right.y * x + s.up.y * y + s.forward.y * z) * u,
                              (s.right.z * x + s.up.z * y + s.forward.z * z) * u };
        return r;
    }
    ages_vec3 unmap(const ages_vec3& p) const
    {
        const float m = s.meters_per_unit;
        const ages_vec3 r = { (p.x * s.right.x + p.y * s.right.y + p.z * s.right.z) * m,
                              (p.x * s.up.x + p.y * s.up.y + p.z * s.up.z) * m,
                              (p.x * s.forward.x + p.y * s.forward.y + p.z * s.forward.z) * m };
        return r;
    }
};

inline Space unity_space()
{
    return { { sizeof(ages_space), AGES_SPACE_VERSION, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 0, 0 }, AGES_HANDED_LEFT, 1.0f, 0 } };
}

inline Space zup_space()
{
    return { { sizeof(ages_space), AGES_SPACE_VERSION, { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 }, AGES_HANDED_RIGHT, 0.01f, 0 } };
}

struct Street {
    float from[3], to[3];
};

struct Lib {
    Space space;
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    const ages_crowd_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Lib(const Space& sp = unity_space()) : space(sp)
    {
        host.size = sizeof host;
        host.version = AGES_HOST_API_VERSION;
        host.space = &space.s;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        api = static_cast<const ages_crowd_api*>(desc->api);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
    }
    ~Lib() { desc->shutdown(ctx); }
    Lib(const Lib&) = delete;

    // Streets of two lanes (one each way), 1.5 m wide each.
    Bytes cook(const std::vector<Street>& streets) const
    {
        const float u = 1.0f / space.s.meters_per_unit;
        const ages_crowd_lane_desc lanes[2] = { { 1.5f * u, AGES_CROWD_LANE_FORWARD, 1 },
                                                { 1.5f * u, AGES_CROWD_LANE_BACKWARD, 1 } };
        const ages_crowd_lane_profile profile = { 0, 2 };
        std::vector<ages_crowd_shape> shapes;
        std::vector<ages_crowd_shape_point> points;
        for (const Street& s : streets) {
            const ages_crowd_shape shape = { AGES_CROWD_SHAPE_SPLINE, 0, uint32_t(points.size()), 2, 0, 0 };
            shapes.push_back(shape);
            for (int i = 0; i < 2; ++i) {
                const float* p = i ? s.to : s.from;
                ages_crowd_shape_point point = {};
                point.position = space.map(p[0], p[1], p[2]);
                point.type = AGES_CROWD_POINT_SHARP;
                point.profile = AGES_CROWD_NO_LANE;
                points.push_back(point);
            }
        }
        ages_crowd_graph_desc d = {};
        d.size = sizeof d;
        d.version = AGES_CROWD_GRAPH_DESC_VERSION;
        d.lanes = lanes;
        d.profiles = &profile;
        d.shapes = shapes.data();
        d.points = points.data();
        d.lane_count = 2;
        d.profile_count = 1;
        d.shape_count = uint32_t(shapes.size());
        d.point_count = uint32_t(points.size());
        Bytes blob;
        const ages_writer w = { &blob, write_bytes };
        CHECK(api->graph_build(ctx, &d, &w) == AGES_OK);
        return blob;
    }

    // A closed ring of four 40 m streets plus one diagonal.
    static std::vector<Street> block()
    {
        return { { { -20, 0, 20 }, { 20, 0, 20 } }, { { 20, 0, 20 }, { 20, 0, -20 } },
                 { { 20, 0, -20 }, { -20, 0, -20 } }, { { -20, 0, -20 }, { -20, 0, 20 } },
                 { { -20, 0, 20 }, { 20, 0, -20 } } };
    }

    void assets(const std::vector<Street>& streets, uint32_t type_flags = ~0u) const
    {
        const Bytes blob = cook(streets);
        CHECK(api->graph_register(ctx, 1, blob.data(), blob.size()) == AGES_OK);
        ages_crowd_agent_type type;
        CHECK(api->default_agent_type(ctx, &type) == AGES_OK);
        if (type_flags != ~0u) type.flags = type_flags;
        CHECK(api->agent_type_register(ctx, 7, &type) == AGES_OK);
    }

    ages_crowd_world world(uint32_t capacity = 1024) const
    {
        ages_crowd_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_CROWD_WORLD_DESC_VERSION;
        d.graph_id = 1;
        d.seed = 1234;
        d.agent_capacity = capacity;
        ages_crowd_world w = {};
        CHECK(api->world_create(ctx, &d, &w) == AGES_OK);
        return w;
    }

    std::vector<ages_crowd_agent> spawn(ages_crowd_world w, uint32_t count, uint32_t lanes) const
    {
        std::vector<ages_crowd_agent_desc> d(count);
        for (uint32_t i = 0; i < count; ++i) {
            d[i] = {};
            d[i].type_id = 7;
            d[i].user = i;
            d[i].lane = i % lanes;
            d[i].distance = float((i * 7) % 35) / space.s.meters_per_unit;
            d[i].goal.kind = AGES_CROWD_GOAL_WANDER;
        }
        std::vector<ages_crowd_agent> out(count);
        CHECK(api->agents_create(ctx, w, d.data(), count, out.data()) == AGES_OK);
        return out;
    }

    std::vector<ages_crowd_agent_state> states(ages_crowd_world w, const std::vector<ages_crowd_agent>& a) const
    {
        std::vector<ages_crowd_agent_state> s(a.size());
        CHECK(api->agents_get(ctx, w, a.data(), uint32_t(a.size()), s.data()) == AGES_OK);
        return s;
    }

    void run(ages_crowd_world w, int frames, float dt = 1.0f / 30.0f) const
    {
        for (int i = 0; i < frames; ++i) CHECK(api->step(ctx, w, dt, nullptr, 0) == AGES_OK);
    }

    Bytes save() const
    {
        Bytes b;
        const ages_writer w = { &b, write_bytes };
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return b;
    }
};

inline bool same_states(const std::vector<ages_crowd_agent_state>& a, const std::vector<ages_crowd_agent_state>& b)
{
    return a.size() == b.size() && memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0;
}

inline float dist(const ages_vec3& a, const ages_vec3& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return sqrtf(x * x + y * y + z * z);
}

}  // namespace crowdtest
