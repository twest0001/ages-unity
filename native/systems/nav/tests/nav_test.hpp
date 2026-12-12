// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the nav tests: a leak-counting host in three engine spaces, checks,
// and a scene in (forward, right, up) metres so every host gets the same world.
// Written against the public header only. Not compiled yet: nav has no
// CMakeLists.txt until Recast is vendored and the glue exists.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "ages/ages_nav.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                      \
    do {                                                                              \
        if (!(c)) {                                                                   \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                       \
        }                                                                             \
    } while (0)

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done()
{
    CHECK(g_live == 0);
    return g_failures ? 1 : 0;
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (size > (1ull << 32)) return nullptr;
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

enum SpaceKind { kZUpCm = 0, kYUpLeft = 1, kYUpRight = 2 };

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    explicit Host(SpaceKind kind)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        if (kind == kZUpCm) {
            space.up = {0, 0, 1};
            space.forward = {1, 0, 0};
            space.right = {0, 1, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 0.01f;
        } else {
            const bool left = kind == kYUpLeft;
            space.up = {0, 1, 0};
            space.forward = {0, 0, left ? 1.0f : -1.0f};
            space.right = {1, 0, 0};
            space.handedness = left ? AGES_HANDED_LEFT : AGES_HANDED_RIGHT;
            space.meters_per_unit = 1.0f;
        }
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;

    // Scene metres (forward, right, up) -> host units.
    ages_vec3 at(double f, double r, double u) const
    {
        const ages_vec3 a = space.forward, b = space.right, c = space.up;
        const double k = 1.0 / double(space.meters_per_unit);
        return {float((f * a.x + r * b.x + u * c.x) * k), float((f * a.y + r * b.y + u * c.y) * k),
                float((f * a.z + r * b.z + u * c.z) * k)};
    }
    // Metres between two host points.
    double metres(ages_vec3 p, ages_vec3 q) const
    {
        const double x = p.x - q.x, y = p.y - q.y, z = p.z - q.z;
        return sqrt(x * x + y * y + z * z) * double(space.meters_per_unit);
    }
};

using Bytes = std::vector<unsigned char>;

inline ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    Bytes* out = static_cast<Bytes*>(user);
    const unsigned char* p = static_cast<const unsigned char*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

template <class T>
ages_cview cview(const T* data, size_t count)
{
    return ages_cview{data, uint64_t(count), uint32_t(sizeof(T)), 0};
}
template <class T>
ages_view view(T* data, size_t count)
{
    return ages_view{data, uint64_t(count), uint32_t(sizeof(T)), 0};
}

struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_nav_api* api = nullptr;

    explicit Fixture(SpaceKind kind = kYUpLeft) : host(kind)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_nav_api*>(desc->api);
        CHECK(api->size == sizeof(ages_nav_api));
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    ages_nav_world_desc world_desc() const
    {
        ages_nav_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_NAV_STRUCT_VERSION;
        CHECK(api->settings_default(ctx, &d.settings) == AGES_OK);
        d.max_tiles = 1024;
        d.max_polys_per_tile = 4096;
        d.max_agents = 64;
        d.max_links = 16;
        return d;
    }

    ages_nav_world world() const
    {
        const ages_nav_world_desc d = world_desc();
        ages_nav_world w = {};
        CHECK(api->world_create(ctx, &d, &w) == AGES_OK);
        return w;
    }

    // A flat square of ground, `half` metres to each side of the origin.
    ages_nav_build_result build_ground(ages_nav_world w, double half, const ages_nav_area_volume* volumes = nullptr,
                                       size_t volume_count = 0) const
    {
        const ages_vec3 v[4] = {host.at(-half, -half, 0), host.at(half, -half, 0), host.at(half, half, 0),
                                host.at(-half, half, 0)};
        uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
        // The front normal is taken on raw host numbers: pick the winding that points up.
        const ages_vec3 a = {v[1].x - v[0].x, v[1].y - v[0].y, v[1].z - v[0].z};
        const ages_vec3 b = {v[2].x - v[0].x, v[2].y - v[0].y, v[2].z - v[0].z};
        const ages_vec3 n = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
        if (n.x * host.space.up.x + n.y * host.space.up.y + n.z * host.space.up.z < 0) {
            std::swap(idx[1], idx[2]);
            std::swap(idx[4], idx[5]);
        }
        ages_nav_geometry g = {};
        g.size = sizeof(g);
        g.version = AGES_NAV_STRUCT_VERSION;
        g.vertices = cview(v, 4);
        g.indices = cview(idx, 6);
        g.areas = cview(static_cast<const uint32_t*>(nullptr), 0);
        g.volumes = cview(volumes, volume_count);

        ages_vec3 lo = host.at(-half, -half, -1), hi = lo;
        const ages_vec3 other = host.at(half, half, 3);
        lo = {std::min(lo.x, other.x), std::min(lo.y, other.y), std::min(lo.z, other.z)};
        hi = {std::max(hi.x, other.x), std::max(hi.y, other.y), std::max(hi.z, other.z)};
        uint32_t count = 0;
        api->tiles_in_bounds(ctx, w, &lo, &hi, view(static_cast<ages_nav_tile_coord*>(nullptr), 0), &count);
        CHECK(count > 0);
        std::vector<ages_nav_tile_coord> tiles(count);
        CHECK(api->tiles_in_bounds(ctx, w, &lo, &hi, view(tiles.data(), tiles.size()), &count) == AGES_OK);

        ages_nav_build_desc bd = {};
        bd.size = sizeof(bd);
        bd.version = AGES_NAV_STRUCT_VERSION;
        bd.world = w;
        bd.geometry = &g;
        bd.tiles = cview(tiles.data(), tiles.size());
        ages_nav_build build = {};
        uint32_t jobs = 0;
        CHECK(api->build_begin(ctx, &bd, &build, &jobs) == AGES_OK);
        for (uint32_t i = 0; i < jobs; ++i) CHECK(api->build_range(ctx, build, i, i + 1, 0) == AGES_OK);
        ages_nav_build_result r = {};
        r.size = sizeof(r);
        r.version = AGES_NAV_STRUCT_VERSION;
        CHECK(api->build_end(ctx, build, &r) == AGES_OK);
        return r;
    }

    ages_nav_world_info info(ages_nav_world w) const
    {
        ages_nav_world_info i = {};
        i.size = sizeof(i);
        i.version = AGES_NAV_STRUCT_VERSION;
        CHECK(api->world_get_info(ctx, w, &i) == AGES_OK);
        return i;
    }
};

// Agents the way an engine drives them: it owns positions and integrates what
// the library asks for.
struct Crowd {
    Fixture& fx;
    ages_nav_world world;
    std::vector<ages_nav_agent_state> states;
    std::vector<ages_nav_agent_output> outputs;
    std::vector<ages_nav_event> events;

    Crowd(Fixture& f, ages_nav_world w) : fx(f), world(w) {}

    ages_nav_agent add(ages_vec3 position)
    {
        ages_nav_agent_params p = {};
        CHECK(fx.api->agent_params_default(fx.ctx, &p) == AGES_OK);
        p.radius_m = 0.35f;
        ages_nav_agent a = {};
        CHECK(fx.api->agent_add(fx.ctx, world, &p, &position, &a) == AGES_OK);
        ages_nav_agent_state s = {};
        s.agent = a;
        s.position = position;
        states.push_back(s);
        return a;
    }

    void move(ages_nav_agent a, ages_vec3 goal)
    {
        ages_nav_move m = {};
        m.agent = a;
        m.goal = goal;
        m.flags = AGES_NAV_MOVE_STOP_AT_GOAL | AGES_NAV_MOVE_ALLOW_PARTIAL;
        m.acceptance_radius_m = 0.1f;
        CHECK(fx.api->agents_move(fx.ctx, world, cview(&m, 1)) == AGES_OK);
    }

    // `grain` is the job size; `reverse` runs the jobs last first.
    void step(float dt, uint32_t grain = 1, bool reverse = false)
    {
        ages_nav_frame frame = {};
        frame.size = sizeof(frame);
        frame.version = AGES_NAV_STRUCT_VERSION;
        frame.dt = dt;
        frame.max_path_requests = 64;
        uint32_t jobs = 0;
        CHECK(fx.api->update_begin(fx.ctx, world, &frame, cview(states.data(), states.size()), &jobs) == AGES_OK);
        const uint32_t chunks = (jobs + grain - 1) / grain;
        for (uint32_t c = 0; c < chunks; ++c) {
            const uint32_t k = reverse ? chunks - 1 - c : c;
            CHECK(fx.api->update_range(fx.ctx, world, k * grain, std::min(jobs, (k + 1) * grain), 0) == AGES_OK);
        }
        const ages_nav_world_info info = fx.info(world);
        outputs.assign(info.agent_count, ages_nav_agent_output{});
        events.assign(info.max_events, ages_nav_event{});
        ages_nav_frame_result r = {};
        r.size = sizeof(r);
        r.version = AGES_NAV_STRUCT_VERSION;
        CHECK(fx.api->update_end(fx.ctx, world, view(outputs.data(), outputs.size()),
                                 view(events.data(), events.size()), &r) == AGES_OK);
        events.resize(r.events_written);
        for (const ages_nav_agent_output& o : outputs)
            for (ages_nav_agent_state& s : states)
                if (s.agent.id == o.agent.id) {
                    s.velocity = o.desired_velocity;
                    s.position.x += o.desired_velocity.x * dt;
                    s.position.y += o.desired_velocity.y * dt;
                    s.position.z += o.desired_velocity.z * dt;
                }
    }
};

} // namespace test
