// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the face rig tests: a leak-counting host in any space, checks, a
// loaded plugin and byte helpers.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_facerig.h"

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

#define CHECK_NEAR(actual_, expected_, tolerance_)                                        \
    do {                                                                                  \
        const double va = (actual_), vb = (expected_);                                    \
        if (!(fabs(va - vb) <= (tolerance_))) {                                           \
            if (test::g_failures < 30)                                                    \
                printf("  %s:%d: failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__,     \
                       #actual_, va, #expected_, vb);                                     \
            ++test::g_failures;                                                           \
        }                                                                                 \
    } while (0)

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
    __atomic_add_fetch(&g_live, 1, __ATOMIC_RELAXED);
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    __atomic_sub_fetch(&g_live, 1, __ATOMIC_RELAXED);
    free(static_cast<void**>(p)[-1]);
}
inline bool g_quiet = false;
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR && !g_quiet) printf("  [%s] %s\n", system, msg);
}

// The spaces of three engines (names only describe the convention).
enum SpaceKind { kZUpCm = 0, kYUpLeft = 1, kYUpRight = 2 };

inline ages_space make_space(SpaceKind kind)
{
    ages_space s = {};
    s.size = sizeof(s);
    s.version = AGES_SPACE_VERSION;
    if (kind == kZUpCm) {
        s.up = {0, 0, 1};
        s.forward = {1, 0, 0};
        s.right = {0, 1, 0};
        s.handedness = AGES_HANDED_LEFT;
        s.meters_per_unit = 0.01f;
    } else {
        s.up = {0, 1, 0};
        s.forward = {0, 0, kind == kYUpLeft ? 1.0f : -1.0f};
        s.right = {1, 0, 0};
        s.handedness = kind == kYUpLeft ? AGES_HANDED_LEFT : AGES_HANDED_RIGHT;
        s.meters_per_unit = 1.0f;
    }
    return s;
}

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

// A loaded plugin.
struct Plugin {
    ages_space space;
    ages_host_api host = {};
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_facerig_api* api = nullptr;

    explicit Plugin(SpaceKind kind = kYUpLeft) : space(make_space(kind))
    {
        host.size = sizeof(host);
        host.version = AGES_HOST_API_VERSION;
        host.space = &space;
        host.mem_alloc = mem_alloc;
        host.mem_free = mem_free;
        host.log = log_line;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host, &ctx) == AGES_OK);
        api = static_cast<const ages_facerig_api*>(desc->api);
    }
    ~Plugin()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Plugin(const Plugin&) = delete;

    Bytes cook(const ages_facerig_rig_desc& d) const
    {
        Bytes out;
        const ages_writer w = {&out, write_bytes};
        CHECK(api->rig_cook(ctx, &d, &w) == AGES_OK);
        return out;
    }
    ages_result add(ages_asset_id id, const Bytes& blob) const
    {
        return api->asset_register(ctx, id, blob.data(), blob.size(), 0);
    }
    ages_facerig_instance create(ages_asset_id rig, uint32_t lod = 0, uint64_t user = 0) const
    {
        ages_facerig_instance_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_FACERIG_INSTANCE_DESC_VERSION;
        d.rig = rig;
        d.lod = lod;
        d.user_data = user;
        ages_facerig_instance h = {};
        CHECK(api->instance_create(ctx, &d, &h) == AGES_OK);
        return h;
    }
    ages_facerig_rig_info info(ages_asset_id id) const
    {
        ages_facerig_rig_info i = {};
        i.size = sizeof(i);
        i.version = AGES_FACERIG_RIG_INFO_VERSION;
        CHECK(api->rig_info(ctx, id, &i) == AGES_OK);
        return i;
    }
    void set(ages_facerig_instance h, int32_t kind, uint16_t index, float value) const
    {
        CHECK(api->instance_set_controls(ctx, h, kind, &index, &value, 1) == AGES_OK);
    }
    std::vector<float> values(ages_facerig_instance h, int32_t stage) const
    {
        std::vector<float> v(1024);
        uint32_t n = 0;
        CHECK(api->instance_get_values(ctx, h, stage, v.data(), uint32_t(v.size()), &n) == AGES_OK);
        v.resize(n);
        return v;
    }
};

// One instance's outputs. Pre-filled with junk, so a skipped slot shows.
struct Output {
    std::vector<ages_transform> joints;
    std::vector<float> blends, maps;
    int32_t result = 12345;

    Output() = default;
    explicit Output(const ages_facerig_rig_info& i) : joints(i.joint_count), blends(i.blend_shape_count), maps(i.anim_map_count)
    {
        if (!joints.empty()) memset(joints.data(), 0x5a, joints.size() * sizeof(ages_transform));
        for (float& f : blends) f = 77.0f;
        for (float& f : maps) f = 77.0f;
    }
    void evaluate(const Plugin& p, ages_facerig_instance h, uint32_t flags = 0, const float* controls = nullptr)
    {
        const uint32_t zero = 0;
        ages_facerig_frame f = {};
        f.size = sizeof(f);
        f.version = AGES_FACERIG_FRAME_VERSION;
        f.instance_count = 1;
        f.flags = flags;
        f.instances = &h;
        f.control_values = controls;
        f.control_offsets = &zero;
        f.joints = joints.data();
        f.joint_offsets = &zero;
        f.blend_weights = blends.data();
        f.blend_offsets = &zero;
        f.map_weights = maps.data();
        f.map_offsets = &zero;
        f.results = &result;
        p.api->evaluate_range(p.ctx, &f, 0, 1, 0);
    }
    bool same(const Output& o) const
    {
        return joints.size() == o.joints.size() && blends == o.blends && maps == o.maps &&
               (joints.empty() || memcmp(joints.data(), o.joints.data(), joints.size() * sizeof(ages_transform)) == 0);
    }
};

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

}  // namespace test
