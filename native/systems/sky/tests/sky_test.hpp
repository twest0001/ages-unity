// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the sky tests: a leak-counting host in any space, checks, a scene
// expressed in (forward, right, up) metres so that every host gets the same
// physical world, and a plugin/sky/view fixture.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_sky.h"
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
    Vec scene(const ages_sky_f4& v) const { return scene(v.x, v.y, v.z); }
};

inline Vec normalize(Vec v)
{
    const double l = sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / l, v.y / l, v.z / l};
}
inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// A loaded plugin with one sky and one main view.
struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_sky_api* api = nullptr;
    ages_sky sky = {};
    ages_sky_view view = {};

    explicit Fixture(SpaceKind kind = kZUpCm, int32_t preset = AGES_SKY_PRESET_DESKTOP) : host(kind)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_sky_api*>(desc->api);
        ages_sky_desc sd = {};
        sd.size = sizeof(sd);
        sd.version = AGES_SKY_DESC_VERSION;
        sd.quality_preset = preset;
        CHECK(api->sky_create(ctx, &sd, &sky) == AGES_OK);
        view = create_view(AGES_SKY_VIEW_MAIN);
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    ages_sky_view create_view(int32_t kind) const
    {
        ages_sky_view_desc vd = {};
        vd.size = sizeof(vd);
        vd.version = AGES_SKY_VIEW_DESC_VERSION;
        vd.kind = kind;
        ages_sky_view v = {};
        CHECK(api->view_create(ctx, sky, &vd, &v) == AGES_OK);
        return v;
    }

    ages_sky_atmosphere atmosphere() const
    {
        ages_sky_atmosphere a = {};
        a.size = sizeof(a);
        a.version = AGES_SKY_ATMOSPHERE_VERSION;
        CHECK(api->get_atmosphere(ctx, sky, &a) == AGES_OK);
        return a;
    }
    ages_sky_height_fog fog() const
    {
        ages_sky_height_fog f = {};
        f.size = sizeof(f);
        f.version = AGES_SKY_HEIGHT_FOG_VERSION;
        CHECK(api->get_height_fog(ctx, sky, &f) == AGES_OK);
        return f;
    }
    ages_sky_clouds clouds() const
    {
        ages_sky_clouds c = {};
        c.size = sizeof(c);
        c.version = AGES_SKY_CLOUDS_VERSION;
        CHECK(api->get_clouds(ctx, sky, &c) == AGES_OK);
        return c;
    }
    ages_sky_quality quality() const
    {
        ages_sky_quality q = {};
        q.size = sizeof(q);
        q.version = AGES_SKY_QUALITY_VERSION;
        CHECK(api->get_quality(ctx, sky, &q) == AGES_OK);
        return q;
    }
    // Sun at `elevation` degrees, azimuth degrees from scene forward toward right.
    ages_sky_light sun(double elevation, double azimuth = 30.0) const
    {
        ages_sky_light l = {};
        CHECK(api->default_light(ctx, &l) == AGES_OK);
        const double e = elevation * M_PI / 180.0, a = azimuth * M_PI / 180.0;
        l.direction_to_light = host.dir({cos(e) * cos(a), cos(e) * sin(a), sin(e)});
        return l;
    }
    void set_sun(double elevation, double azimuth = 30.0) const
    {
        const ages_sky_light l = sun(elevation, azimuth);
        CHECK(api->set_lights(ctx, sky, &l, 1) == AGES_OK);
    }
};

// A perspective frame (reversed-Z, [0,1] depth, UV down) for a camera given in
// scene metres, looking along `forward` (scene).
inline ages_sky_frame_input frame_input(const Host& host, Vec position_m, Vec forward_s, uint32_t frame = 0)
{
    ages_sky_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_SKY_FRAME_INPUT_VERSION;
    host.point(position_m, in.camera_position);
    const Vec f = normalize(forward_s);
    const Vec up_s = fabs(f.z) > 0.99 ? Vec{1, 0, 0} : Vec{0, 0, 1};
    // Scene axes are (forward, right, up): right = up x forward in that frame.
    const Vec right = normalize(cross(up_s, f));
    const Vec up = cross(f, right);
    const ages_vec3 hf = host.dir(f), hr = host.dir(right), hu = host.dir(up);
    in.camera_forward = hf;
    in.clip_flags = AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE | AGES_SKY_CLIP_REVERSED_Z | AGES_SKY_CLIP_UV_Y_DOWN;
    const float near_m = 0.1f;
    in.near_plane = near_m / host.space.meters_per_unit;
    const float tan_half = 0.5773503f; // 60 degree vertical field of view
    const float sy = 1.0f / tan_half, sx = sy * 9.0f / 16.0f;
    float* m = in.camera_relative_to_clip;
    const float rows[4][4] = {{sx * hr.x, sx * hr.y, sx * hr.z, 0},
                              {sy * hu.x, sy * hu.y, sy * hu.z, 0},
                              {0, 0, 0, in.near_plane},
                              {hf.x, hf.y, hf.z, 0}};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) m[c * 4 + r] = rows[r][c];
    in.viewport_width = 1920;
    in.viewport_height = 1080;
    in.buffer_width = 1920;
    in.buffer_height = 1080;
    in.frame_index = frame;
    in.flags = AGES_SKY_FRAME_FOG_SHOW;
    in.delta_time = 1.0f / 60.0f;
    in.pre_exposure = 1.0f;
    return in;
}

struct Frame {
    ages_sky_frame_output out = {};
    ages_sky_gpu_constants constants = {};
    ages_sky_gpu_fog_volume volumes[AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW] = {};

    ages_result build(const Fixture& fx, const ages_sky_frame_input& in, ages_sky_view view)
    {
        out = {};
        out.size = sizeof(out);
        out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
        const ages_view records = {volumes, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(volumes[0]), 0};
        return fx.api->build_frame(fx.ctx, fx.sky, view, &in, &out, &constants, &records);
    }
    ages_result build(const Fixture& fx, const ages_sky_frame_input& in) { return build(fx, in, fx.view); }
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
