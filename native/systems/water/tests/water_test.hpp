// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the water tests: a leak-counting host in any space, checks, a scene
// in (forward, right, up) metres so every host gets the same physical world, and
// a plugin/world fixture.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_water.h"
#include "ages/core/blob.hpp"

#ifndef M_PI // not part of ISO C++
#define M_PI 3.14159265358979323846
#endif

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                            \
    do {                                                                                                    \
        if (!(c)) {                                                                                         \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);             \
            ++test::g_failures;                                                                             \
        }                                                                                                   \
    } while (0)

#define CHECK_NEAR(actual_, expected_, tolerance_)                                                          \
    do {                                                                                                    \
        const double va = (actual_), vb = (expected_);                                                      \
        if (!(fabs(va - vb) <= (tolerance_))) {                                                             \
            if (test::g_failures < 30)                                                                      \
                printf("  %s:%d: failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #actual_, va,         \
                       #expected_, vb);                                                                     \
            ++test::g_failures;                                                                             \
        }                                                                                                   \
    } while (0)

// Run one item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done() { return g_failures ? 1 : 0; }

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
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

// The spaces of three engines (names only describe the convention).
enum SpaceKind { kZUpCm = 0, kYUpLeft = 1, kYUpRight = 2 };

struct Vec {
    double x, y, z;
};

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    explicit Host(SpaceKind kind = kZUpCm)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        if (kind == kZUpCm) {
            space.up = {0, 0, 1};
            space.forward = {1, 0, 0};
            space.right = {0, 1, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 0.01f;
        } else if (kind == kYUpLeft) {
            space.up = {0, 1, 0};
            space.forward = {0, 0, 1};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 1.0f;
        } else {
            space.up = {0, 1, 0};
            space.forward = {0, 0, -1};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_RIGHT;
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

    // Scene (forward, right, up) -> host axes. `scale` 1 for directions.
    ages_vec3 dir(Vec s) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {float(s.x * f.x + s.y * r.x + s.z * u.x), float(s.x * f.y + s.y * r.y + s.z * u.y),
                float(s.x * f.z + s.y * r.z + s.z * u.z)};
    }
    // Scene metres -> host units.
    void point(Vec s, double out[3]) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        const double k = 1.0 / double(space.meters_per_unit);
        out[0] = (s.x * f.x + s.y * r.x + s.z * u.x) * k;
        out[1] = (s.x * f.y + s.y * r.y + s.z * u.y) * k;
        out[2] = (s.x * f.z + s.y * r.z + s.z * u.z) * k;
    }
    // Host vector -> scene components (the basis is orthonormal).
    Vec scene(float x, float y, float z) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {double(x) * f.x + double(y) * f.y + double(z) * f.z, double(x) * r.x + double(y) * r.y + double(z) * r.z,
                double(x) * u.x + double(y) * u.y + double(z) * u.z};
    }

    ages_vec3 pos(Vec s) const
    {
        double p[3];
        point(s, p);
        return {float(p[0]), float(p[1]), float(p[2])};
    }
    float len(double metres) const { return float(metres / double(space.meters_per_unit)); }
};

// A loaded plugin with one world, and shorthands for bodies and floaters.
struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_water_api* api = nullptr;
    ages_water_world world = {};

    explicit Fixture(SpaceKind kind = kYUpLeft, bool with_world = true) : host(kind)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_water_api*>(desc->api);
        if (with_world) world = create_world();
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    ages_water_world_desc world_desc() const
    {
        ages_water_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_WATER_WORLD_DESC_VERSION;
        CHECK(api->default_world(ctx, &d) == AGES_OK);
        return d;
    }
    ages_water_world create_world() const
    {
        const ages_water_world_desc d = world_desc();
        ages_water_world w = {};
        CHECK(api->world_create(ctx, &d, &w) == AGES_OK);
        return w;
    }
    ages_water_spline_point spline_point(Vec s, double width = 0, double depth = 0, double speed = 0) const
    {
        ages_water_spline_point p = {};
        p.position = host.pos(s);
        p.width = host.len(width);
        p.depth = host.len(depth);
        p.velocity = host.len(speed);
        return p;
    }
    // A body desc over `points`; tangents are zero, so closed outlines have straight edges.
    ages_water_body_desc body_desc(int32_t type, const std::vector<ages_water_spline_point>& points,
                                   ages_water_waves waves = {}, uint32_t flags = 0) const
    {
        ages_water_body_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_WATER_BODY_DESC_VERSION;
        CHECK(api->default_body(ctx, type, &d) == AGES_OK);
        d.flags = flags;
        d.points = points.data();
        d.point_count = uint32_t(points.size());
        d.waves = waves;
        return d;
    }
    ages_water_body add(const ages_water_body_desc& d) const
    {
        ages_water_body b = {};
        CHECK(api->body_create(ctx, world, &d, &b) == AGES_OK);
        return b;
    }
    std::vector<ages_water_spline_point> square(double half, double up = 0, double depth = 5, double forward = 0,
                                                double right = 0) const
    {
        return {spline_point({forward - half, right - half, up}, 0, depth),
                spline_point({forward - half, right + half, up}, 0, depth),
                spline_point({forward + half, right + half, up}, 0, depth),
                spline_point({forward + half, right - half, up}, 0, depth)};
    }
    ages_water_body add_lake(double half, ages_water_waves waves = {}, double up = 0, double depth = 5) const
    {
        const std::vector<ages_water_spline_point> p = square(half, up, depth);
        return add(body_desc(AGES_WATER_BODY_LAKE, p, waves));
    }
    ages_water_waves generated_waves(uint32_t count = 8, int32_t seed = 3) const
    {
        ages_water_wave_gen g = {};
        g.size = sizeof(g);
        g.version = AGES_WATER_WAVE_GEN_VERSION;
        CHECK(api->default_wave_gen(ctx, &g) == AGES_OK);
        g.num_waves = count;
        g.seed = seed;
        ages_water_waves w = {};
        CHECK(api->waves_create_generated(ctx, &g, &w) == AGES_OK);
        return w;
    }
    ages_water_sample query(Vec s, double time = 0, uint32_t flags = 0) const
    {
        const ages_vec3 p = host.pos(s);
        ages_water_sample out = {};
        CHECK(api->query(ctx, world, time, &p, 1, flags, &out) == AGES_OK);
        return out;
    }
    ages_water_buoyancy buoyancy() const
    {
        ages_water_buoyancy b = {};
        b.size = sizeof(b);
        b.version = AGES_WATER_BUOYANCY_VERSION;
        CHECK(api->default_buoyancy(ctx, &b) == AGES_OK);
        return b;
    }
    // Pontoons at scene offsets (metres) from the centre of mass, all of one radius.
    ages_water_floater add_pontoons(const std::vector<Vec>& offsets, double radius,
                                    const ages_water_buoyancy* params = nullptr) const
    {
        std::vector<ages_water_pontoon> p(offsets.size());
        for (size_t i = 0; i < p.size(); ++i) {
            p[i] = ages_water_pontoon();
            p[i].position = host.pos(offsets[i]);
            p[i].radius = host.len(radius);
        }
        ages_water_floater_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_WATER_FLOATER_DESC_VERSION;
        d.mode = AGES_WATER_FLOATER_PONTOONS;
        d.pontoon_count = uint32_t(p.size());
        d.pontoons = p.data();
        d.buoyancy = params ? *params : buoyancy();
        ages_water_floater f = {};
        CHECK(api->floater_create(ctx, world, &d, &f) == AGES_OK);
        return f;
    }
    ages_water_floater_state state(ages_water_floater floater, Vec position, double mass_kg = 100) const
    {
        ages_water_floater_state s = {};
        s.floater = floater;
        s.rotation = {0, 0, 0, 1};
        s.position = host.pos(position);
        s.center_of_mass = s.position;
        s.mass_kg = float(mass_kg);
        const float i = float(mass_kg) * host.len(1) * host.len(1) / 6.0f;
        s.inertia = {i, i, i};
        return s;
    }
    void step(const std::vector<ages_water_floater_state>& states, std::vector<ages_water_floater_result>& results,
              double time = 0, float dt = 1.0f / 60.0f) const
    {
        results.assign(states.size(), ages_water_floater_result());
        const uint32_t n = uint32_t(states.size());
        CHECK(api->step_begin(ctx, world, time, dt, states.data(), n) == AGES_OK);
        CHECK(api->step_range(ctx, world, 0, n, results.data()) == AGES_OK);
        CHECK(api->step_end(ctx, world) == AGES_OK);
    }
};

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}
inline Bytes save_state(const ages_plugin_desc* desc, ages_plugin_ctx* ctx)
{
    Bytes out;
    const ages_writer w = {&out, write_bytes};
    CHECK(desc->state_save(ctx, &w) == AGES_OK);
    return out;
}

// splitmix64
struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed) {}
    uint64_t u64()
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    uint32_t below(uint32_t n) { return n ? uint32_t(u64() % n) : 0; }
    float range(float a, float b) { return a + (b - a) * (float(u64() >> 40) / 16777216.0f); }
};

} // namespace test
