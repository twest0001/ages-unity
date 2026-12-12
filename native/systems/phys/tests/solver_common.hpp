// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A test host and small helpers for the Track B plugin tests. Tests drive the
// plugin through its public table only.
#ifndef AGES_PHYS_TESTS_SOLVER_COMMON_HPP
#define AGES_PHYS_TESTS_SOLVER_COMMON_HPP

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>

#include "ages/ages_phys.h"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                         \
        }                                                                    \
    } while (0)
#define CHECK_OK(expr) CHECK((expr) == AGES_OK)
#define CHECK_NEAR(a, b, tol)                                                                       \
    do {                                                                                            \
        const double va_ = (a), vb_ = (b), tol_ = (tol);                                            \
        if (!(fabs(va_ - vb_) <= tol_)) {                                                           \
            fprintf(stderr, "%s:%d: %s = %.9g, expected %.9g (tol %g)\n", __FILE__, __LINE__, #a, va_, vb_, tol_); \
            exit(1);                                                                                \
        }                                                                                           \
    } while (0)

namespace test {

inline ages_vec3 v3(float x, float y, float z) { return ages_vec3{x, y, z}; }
inline ages_vec3 add(ages_vec3 a, ages_vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline ages_vec3 mul(ages_vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
inline float dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline ages_quat identity() { return ages_quat{0, 0, 0, 1}; }

// Z up, X forward, Y right (left-handed), centimetres.
inline ages_space space_ue()
{
    ages_space s = {sizeof(ages_space), AGES_SPACE_VERSION, v3(0, 0, 1), v3(1, 0, 0), v3(0, 1, 0),
                    AGES_HANDED_LEFT, 0.01f, 0};
    return s;
}
// Y up, Z forward, X right (left-handed), metres.
inline ages_space space_unity()
{
    ages_space s = {sizeof(ages_space), AGES_SPACE_VERSION, v3(0, 1, 0), v3(0, 0, 1), v3(1, 0, 0),
                    AGES_HANDED_LEFT, 1.0f, 0};
    return s;
}
// Y up, -Z forward, X right (right-handed), metres.
inline ages_space space_godot()
{
    ages_space s = {sizeof(ages_space), AGES_SPACE_VERSION, v3(0, 1, 0), v3(0, 0, -1), v3(1, 0, 0),
                    AGES_HANDED_RIGHT, 1.0f, 0};
    return s;
}
// The CLI host's space: Z up, X forward, -Y right (right-handed), metres.
inline ages_space space_cli()
{
    ages_space s = {sizeof(ages_space), AGES_SPACE_VERSION, v3(0, 0, 1), v3(1, 0, 0), v3(0, -1, 0),
                    AGES_HANDED_RIGHT, 1.0f, 0};
    return s;
}

struct Host {
    ages_host_api api;
    ages_space space;
    std::atomic<long> live{0};

    explicit Host(const ages_space& s) : space(s)
    {
        memset(&api, 0, sizeof(api));
        api.size = sizeof(ages_host_api);
        api.version = AGES_HOST_API_VERSION;
        api.user = this;
        api.space = &space;
        api.mem_alloc = [](void* u, uint64_t size, uint64_t align, uint32_t) -> void* {
            if (align < 16) align = 16;
            void* raw = malloc(size_t(size + align + sizeof(void*)));
            if (!raw) return nullptr;
            uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
            reinterpret_cast<void**>(at)[-1] = raw;
            ++static_cast<Host*>(u)->live;
            return reinterpret_cast<void*>(at);
        };
        api.mem_free = [](void* u, void* p) {
            if (!p) return;
            --static_cast<Host*>(u)->live;
            free(static_cast<void**>(p)[-1]);
        };
        api.log = [](void*, int32_t level, const char* system, const char* message) {
            if (level >= AGES_LOG_WARN) fprintf(stderr, "[%s] %s\n", system, message);
        };
        api.time_ns = [](void*) -> uint64_t {
            return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
        };
        api.worker_count = [](void*) -> uint32_t { return 1; };
        api.parallel_for = [](void*, uint32_t count, uint32_t, ages_range_fn fn, void* fn_user) {
            if (count) fn(fn_user, 0, count, 0);
        };
    }
    const ages_host_api* get() const { return &api; }
};

struct Blob {   // an ages_writer into memory
    uint8_t* data = nullptr;
    size_t size = 0, cap = 0;
    ages_writer writer;
    Blob()
    {
        writer.user = this;
        writer.write = [](void* u, const void* src, uint64_t n) -> ages_result {
            Blob& b = *static_cast<Blob*>(u);
            if (b.size + n > b.cap) {
                size_t cap = b.cap ? b.cap : 4096;
                while (cap < b.size + n) cap *= 2;
                b.data = static_cast<uint8_t*>(realloc(b.data, cap));
                b.cap = cap;
            }
            if (n) memcpy(b.data + b.size, src, size_t(n));
            b.size += size_t(n);
            return AGES_OK;
        };
    }
    ~Blob() { free(data); }
};

// The plugin with one host.
struct Phys {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    const ages_phys_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    float unit;   // metres per host unit

    explicit Phys(const ages_space& s) : host(s), unit(s.meters_per_unit)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_phys_api*>(desc->api);
        CHECK_OK(desc->init(host.get(), &ctx));
    }
    ~Phys()
    {
        desc->shutdown(ctx);
        CHECK(host.live.load() == 0);
    }
    // A length in metres as host units.
    float m(float metres) const { return metres / unit; }
    // Components along the host's right, up and forward, in metres.
    ages_vec3 ruf(float right, float up, float forward) const
    {
        return mul(add(add(mul(host.space.right, right), mul(host.space.up, up)), mul(host.space.forward, forward)),
                   1.0f / unit);
    }
    float up_of(ages_vec3 p) const { return dot(p, host.space.up) * unit; }          // metres
    float right_of(ages_vec3 p) const { return dot(p, host.space.right) * unit; }
    float forward_of(ages_vec3 p) const { return dot(p, host.space.forward) * unit; }

    ages_phys_world world(uint32_t flags = 0) const
    {
        ages_phys_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_PHYS_WORLD_DESC_VERSION;
        d.flags = flags;
        d.collision_cull_distance = -1;
        ages_phys_world w = {};
        CHECK_OK(api->world_create(ctx, &d, &w));
        return w;
    }

    ages_phys_shape_desc shape(int32_t geom) const
    {
        ages_phys_shape_desc s = {};
        s.local.rot = identity();
        s.local.scale = v3(1, 1, 1);
        s.geom = geom;
        s.flags = AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY;
        s.filter.block_mask = ~0ull;
        s.filter.overlap_mask = ~0ull;
        return s;
    }
    ages_phys_shape_desc sphere(float radius_m) const
    {
        ages_phys_shape_desc s = shape(AGES_PHYS_GEOM_SPHERE);
        s.radius = m(radius_m);
        return s;
    }
    // Half extents in metres along right, up, forward (axis-aligned host axes).
    ages_phys_shape_desc box(float r, float u, float f) const
    {
        ages_phys_shape_desc s = shape(AGES_PHYS_GEOM_BOX);
        const ages_vec3 h = ruf(r, u, f);
        s.p0 = v3(fabsf(h.x), fabsf(h.y), fabsf(h.z));
        return s;
    }
    ages_phys_shape_desc capsule(float radius_m, float half_height_m) const
    {
        ages_phys_shape_desc s = shape(AGES_PHYS_GEOM_CAPSULE);
        s.radius = m(radius_m);
        s.p0 = ruf(0, -half_height_m, 0);
        s.p1 = ruf(0, half_height_m, 0);
        return s;
    }

    ages_phys_body_desc body_desc(int32_t type, ages_vec3 pos, const ages_phys_shape_desc* shapes, uint32_t count) const
    {
        ages_phys_body_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_PHYS_BODY_DESC_VERSION;
        d.type = type;
        d.transform.rot = identity();
        d.transform.pos = pos;
        d.transform.scale = v3(1, 1, 1);
        d.shapes = shapes;
        d.shape_count = count;
        return d;
    }
    ages_phys_body create(ages_phys_world w, const ages_phys_body_desc& d) const
    {
        ages_phys_body b = {};
        CHECK_OK(api->bodies_create(ctx, w, &d, 1, &b));
        return b;
    }
    ages_phys_body body(ages_phys_world w, int32_t type, ages_vec3 pos, const ages_phys_shape_desc& s) const
    {
        return create(w, body_desc(type, pos, &s, 1));
    }
    void step(ages_phys_world w, int frames = 1, float dt = 1.0f / 60.0f, uint32_t substeps = 1) const
    {
        ages_phys_step_desc d = {sizeof(d), AGES_PHYS_STEP_DESC_VERSION, dt, substeps, 0, 0};
        for (int i = 0; i < frames; ++i) CHECK_OK(api->world_step(ctx, w, &d));
    }
    ages_phys_body_state state(ages_phys_world w, ages_phys_body b) const
    {
        ages_phys_body_state s;
        CHECK_OK(api->bodies_get_state(ctx, w, &b, 1, &s));
        return s;
    }
    ages_phys_body_cmd cmd(ages_phys_body b, int32_t kind) const
    {
        ages_phys_body_cmd c = {};
        c.body = b;
        c.kind = kind;
        c.q = identity();
        return c;
    }
    void apply(ages_phys_world w, const ages_phys_body_cmd& c) const { CHECK_OK(api->bodies_apply(ctx, w, &c, 1)); }
};

}  // namespace test

#endif
