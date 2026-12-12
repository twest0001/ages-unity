// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the hair tests: a leak-counting host, checks, and a fixture that cooks
// a patch of horizontal strands and simulates one rigid instance of it.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_hair.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                          \
    do {                                                                                  \
        if (!(c)) {                                                                       \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                           \
        }                                                                                 \
    } while (0)

inline int done(const char* name)
{
    CHECK(g_live == 0);
    printf("%s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", name);
    return g_failures ? 1 : 0;
}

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
inline void AGES_CALL serial_for(void*, uint32_t count, uint32_t, ages_range_fn fn, void* user)
{
    if (count) fn(user, 0u, count, 0u);
}
inline uint32_t AGES_CALL one_worker(void*) { return 1u; }
inline uint64_t AGES_CALL fake_time(void*)
{
    static uint64_t t = 0;
    return t += 1000;
}

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

// A Z-up centimetre host.
struct Host {
    ages_space space = {};
    ages_host_api api = {};
    Host()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 0, 1};
        space.forward = {1, 0, 0};
        space.right = {0, 1, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 0.01f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
        api.parallel_for = serial_for;
        api.worker_count = one_worker;
        api.time_ns = fake_time;
    }
    Host(const Host&) = delete;
};

constexpr uint32_t kStrandsPerSide = 4u;
constexpr uint32_t kStrands = kStrandsPerSide * kStrandsPerSide;
constexpr uint32_t kPoints = 8u;
constexpr float kLength = 20.0f; // cm
constexpr float kHeight = 100.0f;

// Strands 2 cm apart on the plane x = 0 at z = kHeight, growing along +x.
inline Bytes cook_patch(const ages_hair_api* api, ages_plugin_ctx* ctx)
{
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> offsets;
    for (uint32_t i = 0u; i < kStrands; ++i) {
        offsets.push_back((uint32_t)positions.size());
        const float y = 2.0f * (float)(i % kStrandsPerSide), z = kHeight + 2.0f * (float)(i / kStrandsPerSide);
        for (uint32_t k = 0u; k < kPoints; ++k)
            positions.push_back({kLength * (float)k / (float)(kPoints - 1u), y, z});
    }
    offsets.push_back((uint32_t)positions.size());

    ages_hair_groom_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_HAIR_COOK_VERSION;
    d.point_count = (uint32_t)positions.size();
    d.curve_count = kStrands;
    d.positions = positions.data();
    d.curve_offsets = offsets.data();
    ages_hair_cook_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_HAIR_COOK_VERSION;
    CHECK(api->default_cook_settings(ctx, &s) == AGES_OK);
    s.points_per_guide = kPoints;
    s.guide_density = 1.0f;
    s.strand_smoothing = 0.0f;
    s.flags = 0u;
    Bytes blob;
    const ages_writer w = {&blob, write_bytes};
    CHECK(api->groom_cook(ctx, &d, &s, &w) == AGES_OK);
    return blob;
}

struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_hair_api* api = nullptr;
    Bytes blob;
    ages_hair_instance inst = {};
    ages_transform transform = {};
    std::vector<ages_hair_gpu_guide_delta> deltas;
    std::vector<ages_hair_collider> colliders;
    ages_hair_stats stats = {};
    uint32_t guide_points = 0u;

    explicit Fixture(bool with_instance = true)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_hair_api*>(desc->api);
        transform.rot = {0, 0, 0, 1};
        transform.scale = {1, 1, 1};
        blob = cook_patch(api, ctx);
        CHECK(api->asset_register(ctx, 1u, blob.data(), blob.size()) == AGES_OK);
        if (with_instance) create();
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    void create()
    {
        ages_hair_instance_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_HAIR_STRUCT_VERSION;
        d.groom = 1u;
        CHECK(api->instance_create(ctx, &d, &inst) == AGES_OK);
        resize();
    }
    void resize()
    {
        ages_hair_instance_info info = {};
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(api->instance_info(ctx, inst, &info) == AGES_OK);
        guide_points = info.guide_point_count;
        deltas.assign(guide_points, ages_hair_gpu_guide_delta{});
    }
    ages_hair_params params() const
    {
        ages_hair_params p = {};
        p.size = sizeof(p);
        p.version = AGES_HAIR_PARAMS_VERSION;
        CHECK(api->instance_get_params(ctx, inst, &p) == AGES_OK);
        return p;
    }
    ages_hair_frame_input input(float dt)
    {
        ages_hair_frame_input in = {};
        in.instance = inst;
        in.flags = AGES_HAIR_FRAME_SIMULATE;
        in.dt = dt;
        in.transform = transform;
        in.colliders = {colliders.data(), colliders.size(), sizeof(ages_hair_collider), 0};
        in.out_deltas = {deltas.data(), deltas.size(), sizeof(ages_hair_gpu_guide_delta), 0};
        return in;
    }
    void step(float dt = 1.0f / 60.0f)
    {
        const ages_hair_frame_input in = input(dt);
        ages_hair_frame_info info = {};
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(api->frame_begin(ctx, &in, 1u, &info) == AGES_OK);
        if (info.item_count) CHECK(api->simulate_range(ctx, 0u, info.item_count) == AGES_OK);
        stats = {};
        stats.size = sizeof(stats);
        stats.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(api->frame_end(ctx, &stats) == AGES_OK);
    }
    // Guide points in instance space, points_per_guide (= kPoints) per guide, root first.
    std::vector<ages_hair_debug_point> points() const
    {
        std::vector<ages_hair_debug_point> p(guide_points);
        const ages_view out = {p.data(), p.size(), sizeof(ages_hair_debug_point), 0};
        uint32_t count = 0u;
        CHECK(api->debug_guides(ctx, inst, out, &count) == AGES_OK);
        CHECK(count == guide_points);
        return p;
    }
};

inline float length(const ages_vec3& a, const ages_vec3& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return sqrtf(x * x + y * y + z * z);
}

} // namespace test
