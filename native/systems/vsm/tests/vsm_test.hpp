// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the vsm tests: a leak-counting host, checks, scene builders and a
// driver that runs one whole frame and keeps every output.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <vector>

#include "ages/ages_vsm.h"
#include "ages/core/blob.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline std::atomic<long> g_live{0};
inline int g_failures = 0;

#define CHECK(c)                                                                        \
    do {                                                                                \
        if (!(c)) {                                                                     \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                         \
        }                                                                               \
    } while (0)
#define CHECK_OK(c) CHECK((c) == AGES_OK)
#define CHECK_NEAR(a, b, eps) CHECK(fabs(double(a) - double(b)) <= (eps))

// Run one acceptance item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int finish()
{
    CHECK(g_live.load() == 0);
    printf("%s: %d failures\n", g_failures ? "FAILED" : "ok", g_failures);
    return g_failures ? 1 : 0;
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 30)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(static_cast<size_t>(size + align + sizeof(void*))));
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

// Metres, Z up, right-handed: right = -Y.
inline const ages_host_api* host()
{
    static const ages_space space = { sizeof(ages_space), AGES_SPACE_VERSION, { 0, 0, 1 }, { 1, 0, 0 },
                                      { 0, -1, 0 }, AGES_HANDED_RIGHT, 1.0f, 0 };
    static ages_host_api api = {};
    api.size = sizeof(api);
    api.version = AGES_HOST_API_VERSION;
    api.space = &space;
    api.mem_alloc = mem_alloc;
    api.mem_free = mem_free;
    return &api;
}

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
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
    uint32_t below(uint32_t n) { return n ? static_cast<uint32_t>(u64() % n) : 0; }
    float range(float a, float b) { return a + (b - a) * (static_cast<float>(u64() >> 40) / 16777216.0f); }
};

/* ---- scene builders ------------------------------------------------------ */

inline ages_vsm_light_desc directional(float dx, float dy, float dz)
{
    ages_vsm_light_desc d = {};
    d.size = sizeof d;
    d.version = AGES_VSM_LIGHT_DESC_VERSION;
    d.type = AGES_VSM_LIGHT_DIRECTIONAL;
    const float l = sqrtf(dx * dx + dy * dy + dz * dz);
    d.direction[0] = dx / l, d.direction[1] = dy / l, d.direction[2] = dz / l;
    d.source_radius = 0.00465f;
    d.lighting_channel_mask = 1;
    return d;
}

inline ages_vsm_light_desc point_light(double x, double y, double z, float radius)
{
    ages_vsm_light_desc d = directional(0, 0, -1);
    d.type = AGES_VSM_LIGHT_POINT;
    d.position[0] = x, d.position[1] = y, d.position[2] = z;
    d.radius = radius;
    d.source_radius = 0.1f;
    return d;
}

inline ages_vsm_light_desc spot_light(double x, double y, double z, float radius)
{
    ages_vsm_light_desc d = point_light(x, y, z, radius);
    d.type = AGES_VSM_LIGHT_SPOT;
    d.outer_cone_angle = 0.7f;
    return d;
}

// A perspective camera at `origin` looking along +X turned by `yaw` about Z,
// view space x right, y up, z back; reversed depth with an infinite far plane.
inline ages_vsm_view_desc camera(double x, double y, double z, float yaw = 0.0f, float fov_x = 1.5707963f,
                                 int width = 1920, int height = 1080)
{
    ages_vsm_view_desc v = {};
    v.size = sizeof v;
    v.version = AGES_VSM_VIEW_DESC_VERSION;
    v.origin[0] = x, v.origin[1] = y, v.origin[2] = z;
    const float c = cosf(yaw), s = sinf(yaw);
    const float forward[3] = {c, s, 0}, right[3] = {s, -c, 0}, up[3] = {0, 0, 1};
    for (int i = 0; i < 3; ++i) {
        v.world_to_view_rotation[i * 4 + 0] = right[i];
        v.world_to_view_rotation[i * 4 + 1] = up[i];
        v.world_to_view_rotation[i * 4 + 2] = -forward[i];
    }
    v.world_to_view_rotation[15] = 1;
    const float p00 = 1.0f / tanf(fov_x * 0.5f);
    v.view_to_clip[0] = p00;
    v.view_to_clip[5] = p00 * static_cast<float>(width) / static_cast<float>(height);
    v.view_to_clip[11] = -1.0f;
    v.view_to_clip[14] = 0.1f;
    v.viewport_width = width;
    v.viewport_height = height;
    return v;
}

inline ages_vsm_caster_desc caster(double x, double y, double z, uint32_t first, uint32_t count, uint32_t flags = 0,
                                   int32_t mode = AGES_VSM_INVALIDATE_AUTO)
{
    ages_vsm_caster_desc d = {};
    d.size = sizeof d;
    d.version = AGES_VSM_CASTER_DESC_VERSION;
    d.first_instance = first;
    d.instance_count = count;
    d.flags = flags | AGES_VSM_CASTER_CAST_SHADOW;
    d.invalidation_mode = mode;
    d.bounds_center[0] = x, d.bounds_center[1] = y, d.bounds_center[2] = z;
    d.bounds_radius = 0.5f;
    return d;
}

/* ---- the library under test ---------------------------------------------- */

struct Record {
    uint8_t bytes[AGES_VSM_PROJECTION_RECORD_SIZE];
    float f(uint32_t offset) const
    {
        float v;
        memcpy(&v, bytes + offset, 4);
        return v;
    }
    int32_t i(uint32_t offset) const
    {
        int32_t v;
        memcpy(&v, bytes + offset, 4);
        return v;
    }
};
// Byte offsets of the projection record fields the tests read.
constexpr uint32_t kRecViewToClip = 0, kRecLightType = 268, kRecResolutionLodBias = 300, kRecCorner = 320,
                   kRecClipLevel = 328, kRecViewId = 332, kRecFlags = 336, kRecMinMip = 348, kRecLightId = 352;

struct FrameOut {
    ages_vsm_frame_info info = {};
    std::vector<ages_vsm_light_binding> bindings;
    std::vector<uint32_t> ids;
    std::vector<Record> records;
    std::vector<ages_vsm_next_data> next;
    std::vector<ages_vsm_raster_view> views;
    std::vector<uint32_t> dynamic;
    std::vector<ages_vsm_invalidation_item> pre, post;
    ages_vsm_frame_constants constants = {};
};

template <class T>
void append(Bytes* b, const std::vector<T>& v)
{
    const uint64_t n = v.size();
    write_bytes(b, &n, sizeof n);
    if (n) write_bytes(b, v.data(), n * sizeof(T));
}

// Everything a frame produced, for equality tests.
inline Bytes flatten(const FrameOut& o)
{
    Bytes b;
    write_bytes(&b, &o.info, sizeof o.info);
    append(&b, o.bindings);
    append(&b, o.ids);
    append(&b, o.records);
    append(&b, o.next);
    append(&b, o.views);
    append(&b, o.dynamic);
    append(&b, o.pre);
    append(&b, o.post);
    write_bytes(&b, &o.constants, sizeof o.constants);
    return b;
}

struct Vsm {
    const ages_plugin_desc* desc = nullptr;
    const ages_vsm_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    uint32_t frame_number = 0;
    bool owned = true;

    Vsm()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        api = static_cast<const ages_vsm_api*>(desc->api);
        CHECK_OK(desc->init(host(), &ctx));
    }
    // A view onto a context someone else owns (a loader binding); not shut down here.
    Vsm(const ages_plugin_desc* d, ages_plugin_ctx* c) : desc(d), api(static_cast<const ages_vsm_api*>(d->api)), ctx(c), owned(false) {}
    ~Vsm()
    {
        if (owned) desc->shutdown(ctx);
    }
    Vsm(const Vsm&) = delete;
    Vsm& operator=(const Vsm&) = delete;

    ages_vsm_config config()
    {
        ages_vsm_config c;
        CHECK_OK(api->get_config(ctx, &c));
        return c;
    }
    void configure(const ages_vsm_config& c) { CHECK_OK(api->set_config(ctx, &c)); }
    void levels(int first, int last)
    {
        ages_vsm_config c = config();
        c.clipmap_first_level = first;
        c.clipmap_last_level = last;
        c.clipmap_first_coarse_level = -1;
        configure(c);
    }

    ages_vsm_light light(const ages_vsm_light_desc& d)
    {
        ages_vsm_light h = {};
        CHECK_OK(api->light_create(ctx, &d, &h));
        return h;
    }
    ages_vsm_view view(const ages_vsm_view_desc& d)
    {
        ages_vsm_view h = {};
        CHECK_OK(api->view_create(ctx, &d, &h));
        return h;
    }
    ages_vsm_caster cast(const ages_vsm_caster_desc& d)
    {
        ages_vsm_caster h = {};
        CHECK_OK(api->caster_create(ctx, &d, 1, &h));
        return h;
    }
    ages_vsm_stats stats()
    {
        ages_vsm_stats s;
        CHECK_OK(api->get_stats(ctx, &s));
        return s;
    }

    Bytes save()
    {
        Bytes out;
        const ages_writer w = { &out, write_bytes };
        CHECK_OK(desc->state_save(ctx, &w));
        return out;
    }

    // One invalidation phase, the range calls `split` events at a time (0 = all).
    std::vector<ages_vsm_invalidation_item> invalidate(int phase, uint32_t split)
    {
        ages_vsm_invalidation_info info = {};
        CHECK_OK(api->invalidation_begin(ctx, phase, &info));
        std::vector<ages_vsm_invalidation_item> ranged, out(info.end_item_bound);
        const uint32_t step = split ? split : (info.event_count ? info.event_count : 1);
        std::vector<ages_vsm_invalidation_item> part(size_t(info.max_items_per_event) * step);
        // Last batch first: results must not depend on the order jobs run in.
        std::vector<std::vector<ages_vsm_invalidation_item>> batches((info.event_count + step - 1) / step);
        for (size_t b = batches.size(); b-- > 0;) {
            const uint32_t begin = static_cast<uint32_t>(b) * step;
            const uint32_t end = begin + step < info.event_count ? begin + step : info.event_count;
            uint32_t n = 0;
            const ages_view v = { part.data(), part.size(), sizeof(ages_vsm_invalidation_item), 0 };
            CHECK_OK(api->invalidation_range(ctx, phase, begin, end, 0, &v, &n));
            CHECK(n <= size_t(info.max_items_per_event) * (end - begin));
            batches[b].assign(part.begin(), part.begin() + n);
        }
        for (const auto& b : batches) ranged.insert(ranged.end(), b.begin(), b.end());
        uint32_t n = 0;
        const ages_view v = { out.data(), out.size(), sizeof(ages_vsm_invalidation_item), 0 };
        CHECK_OK(api->invalidation_end(ctx, phase, v, &n));
        CHECK(n <= info.end_item_bound);
        out.resize(n);
        // The merged list starts with exactly what the range calls produced.
        CHECK(ranged.size() <= out.size());
        if (ranged.size() <= out.size() && !ranged.empty())
            CHECK(memcmp(ranged.data(), out.data(), ranged.size() * sizeof ranged[0]) == 0);
        return out;
    }

    template <class T>
    std::vector<T> fetch(ages_result (AGES_CALL *get)(ages_plugin_ctx*, ages_view, uint32_t*), uint32_t count)
    {
        std::vector<T> out(count);
        uint32_t n = 0;
        const ages_view v = { out.data(), out.size(), sizeof(T), 0 };
        CHECK_OK(get(ctx, v, &n));
        CHECK(n == count);
        return out;
    }

    FrameOut frame(const std::vector<ages_vsm_view_light>& pairs, uint32_t split = 0, uint32_t flags = 0)
    {
        FrameOut o;
        ages_vsm_frame_desc f = {};
        f.size = sizeof f;
        f.version = AGES_VSM_FRAME_DESC_VERSION;
        f.frame_number = ++frame_number;
        f.flags = flags;
        f.pairs = pairs.data();
        f.pair_count = static_cast<uint32_t>(pairs.size());
        ages_vsm_frame_info begun = {};
        CHECK_OK(api->begin_frame(ctx, &f, &begun));
        o.pre = invalidate(AGES_VSM_PHASE_PRE, split);
        o.post = invalidate(AGES_VSM_PHASE_POST, split);
        const uint32_t step = split ? split : (f.pair_count ? f.pair_count : 1);
        for (uint32_t b = (f.pair_count + step - 1) / step; b-- > 0;) {
            const uint32_t begin = b * step;
            CHECK_OK(api->setup_lights_range(ctx, begin, begin + step < f.pair_count ? begin + step : f.pair_count, 0));
        }
        CHECK_OK(api->commit_setup(ctx, &o.info));
        o.bindings = fetch<ages_vsm_light_binding>(api->get_light_bindings, o.info.light_binding_count);
        o.next = fetch<ages_vsm_next_data>(api->get_next_data, o.info.next_data_count);
        o.views = fetch<ages_vsm_raster_view>(api->get_raster_views, o.info.raster_view_count);
        o.dynamic = fetch<uint32_t>(api->get_dynamic_primitive_bits, o.info.dynamic_primitive_word_count);
        o.ids.resize(o.info.projection_record_count);
        o.records.resize(o.info.projection_record_count);
        uint32_t n = 0;
        const ages_view ids = { o.ids.data(), o.ids.size(), 4, 0 };
        const ages_view recs = { o.records.data(), o.records.size(), AGES_VSM_PROJECTION_RECORD_SIZE, 0 };
        CHECK_OK(api->get_projection_records(ctx, ids, recs, &n));
        CHECK_OK(api->get_frame_constants(ctx, &o.constants));
        CHECK_OK(api->end_frame(ctx));
        return o;
    }

    const Record* record(const FrameOut& o, int32_t id)
    {
        for (size_t i = 0; i < o.ids.size(); ++i)
            if (o.ids[i] == static_cast<uint32_t>(id)) return &o.records[i];
        return nullptr;
    }
};

}  // namespace test
