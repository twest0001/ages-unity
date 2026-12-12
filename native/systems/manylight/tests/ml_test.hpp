// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the manylight tests: a leak-counting host in any space, checks, a
// world expressed in (forward, right, up) metres so that every host gets the
// same physical scene, and a plugin/scene/view fixture.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_manylight.h"
#include "ages/core/blob.hpp"
#include "ages/epic/ages_manylight_epic.h"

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

#define CHECK_NEAR(actual_, expected_, tolerance_)                                    \
    do {                                                                              \
        const double va = (actual_), vb = (expected_);                                \
        if (!(fabs(va - vb) <= (tolerance_))) {                                       \
            if (test::g_failures < 30)                                                \
                printf("  %s:%d: failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #actual_, va, #expected_, vb); \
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

// The exit code; a library that leaks fails the test.
inline int done()
{
    if (g_live != 0) {
        printf("AGES-FAIL leaks: %ld live allocations\n", g_live);
        return 1;
    }
    return g_failures ? 1 : 0;
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 30)) return nullptr;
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

struct Vec {
    double x, y, z; // scene (forward, right, up)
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

    ages_vec3 dir(Vec s) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {float(s.x * f.x + s.y * r.x + s.z * u.x), float(s.x * f.y + s.y * r.y + s.z * u.y),
                float(s.x * f.z + s.y * r.z + s.z * u.z)};
    }
    // Scene metres -> host units.
    ages_vec3 point(Vec m) const
    {
        const double k = 1.0 / double(space.meters_per_unit);
        return dir({m.x * k, m.y * k, m.z * k});
    }
    // Host vector -> scene components (the basis is orthonormal).
    Vec scene(const float v[3]) const
    {
        const ages_vec3 f = space.forward, r = space.right, u = space.up;
        return {double(v[0]) * f.x + double(v[1]) * f.y + double(v[2]) * f.z,
                double(v[0]) * r.x + double(v[1]) * r.y + double(v[2]) * r.z,
                double(v[0]) * u.x + double(v[1]) * u.y + double(v[2]) * u.z};
    }
    float units(double metres) const { return float(metres / double(space.meters_per_unit)); }
};

struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_manylight_api* api = nullptr;
    ages_manylight_scene scene = {};
    ages_manylight_view view = {};

    explicit Fixture(SpaceKind kind = kZUpCm) : host(kind)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_manylight_api*>(desc->api);
        scene = create_scene();
        CHECK(api->view_create(ctx, scene, &view) == AGES_OK);
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    ages_manylight_scene create_scene(uint32_t max_lights = 0) const
    {
        ages_manylight_scene_desc d = {};
        d.size = sizeof(d);
        d.version = 1;
        d.max_lights = max_lights;
        ages_manylight_scene s = {};
        CHECK(api->scene_create(ctx, &d, &s) == AGES_OK);
        return s;
    }
    ages_manylight_light_desc light_desc(int32_t type = AGES_MANYLIGHT_TYPE_POINT) const
    {
        ages_manylight_light_desc d = {};
        d.size = sizeof(d);
        d.version = 1;
        CHECK(api->default_light(ctx, type, &d) == AGES_OK);
        return d;
    }
    // A light at scene position `m` (metres) with range `range_m`.
    ages_manylight_light add(Vec m, double range_m = 10.0, int32_t type = AGES_MANYLIGHT_TYPE_POINT) const
    {
        ages_manylight_light_desc d = light_desc(type);
        d.position = host.point(m);
        d.range = host.units(range_m);
        ages_manylight_light l = {};
        CHECK(api->light_create(ctx, scene, &d, &l) == AGES_OK);
        return l;
    }
};

// A camera at scene `position_m` looking along scene forward: 60 degree vertical
// field of view, reversed-Z infinite projection, [0,1] depth, UV down.
inline ages_manylight_frame_input frame_input(const Host& host, Vec position_m = {0, 0, 0}, uint32_t width = 1920,
                                              uint32_t height = 1080)
{
    ages_manylight_frame_input in = {};
    in.size = sizeof(in);
    in.version = 1;
    const ages_vec3 p = host.point(position_m);
    in.camera_position[0] = p.x;
    in.camera_position[1] = p.y;
    in.camera_position[2] = p.z;
    const ages_vec3 f = host.dir({1, 0, 0}), r = host.dir({0, 1, 0}), u = host.dir({0, 0, 1});
    in.camera_forward = f;
    in.camera_right = r;
    in.camera_up = u;
    in.near_plane = host.units(0.1);
    in.far_plane = host.units(1000.0);
    in.tan_half_fov_y = 0.5773503f;
    in.tan_half_fov_x = in.tan_half_fov_y * float(width) / float(height);
    const float sx = 1.0f / in.tan_half_fov_x, sy = 1.0f / in.tan_half_fov_y;
    const float rows[4][4] = {{sx * r.x, sx * r.y, sx * r.z, 0},
                              {sy * u.x, sy * u.y, sy * u.z, 0},
                              {0, 0, 0, in.near_plane},
                              {f.x, f.y, f.z, 0}};
    for (int row = 0; row < 4; ++row)
        for (int c = 0; c < 4; ++c) in.world_cr_to_clip[c * 4 + row] = rows[row][c];
    in.view_width = width;
    in.view_height = height;
    in.flags = AGES_MANYLIGHT_CLIP_DEPTH_ZERO_TO_ONE | AGES_MANYLIGHT_CLIP_REVERSED_Z | AGES_MANYLIGHT_CLIP_UV_Y_DOWN;
    in.pre_exposure = 1.0f;
    in.delta_time = 1.0f / 60.0f;
    return in;
}

constexpr uint32_t kCapacity = 256;

// Zero-filled storage so that two frames can be compared with memcmp.
struct Frame {
    ages_manylight_frame_output out = {};
    ages_manylight_gpu_constants constants = {};
    ages_manylight_gpu_light lights[kCapacity] = {};
    uint32_t prev[kCapacity] = {};
    float ratio[kCapacity] = {};

    ages_result build(const Fixture& fx, const ages_manylight_frame_input& in, ages_manylight_view view,
                      uint32_t capacity = kCapacity)
    {
        memset(static_cast<void*>(this), 0, sizeof(*this));
        out.size = sizeof(out);
        out.version = 1;
        const ages_view l = {lights, capacity, sizeof(lights[0]), 0};
        const ages_view p = {prev, capacity, sizeof(prev[0]), 0};
        const ages_view r = {ratio, capacity, sizeof(ratio[0]), 0};
        return fx.api->build_frame(fx.ctx, fx.scene, view, &in, &out, &constants, &l, &p, &r);
    }
    ages_result build(const Fixture& fx, const ages_manylight_frame_input& in) { return build(fx, in, fx.view); }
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

} // namespace test
