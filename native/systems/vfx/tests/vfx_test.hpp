// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the vfx tests: a leak-counting host (Z up), checks, an effect blob
// builder and a plugin + world fixture.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_vfx.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                \
    do {                                                                                        \
        if (!(c)) {                                                                             \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                                 \
        }                                                                                       \
    } while (0)

#define CHECK_NEAR(actual_, expected_, tolerance_)                                                  \
    do {                                                                                            \
        const double va = (actual_), vb = (expected_);                                              \
        if (!(fabs(va - vb) <= (tolerance_))) {                                                     \
            if (test::g_failures < 30)                                                              \
                printf("  %s:%d: failed: %s = %.9g, expected %.9g\n", __FILE__, __LINE__, #actual_, \
                       va, vb);                                                                     \
            ++test::g_failures;                                                                     \
        }                                                                                           \
    } while (0)

// The fixture is destroyed after `return test::done(..)` is evaluated, so leaks are checked at exit.
inline void check_leaks_at_exit()
{
    if (g_live != 0) {
        printf("  leak: %ld allocations live at exit\n  AGES-FAIL leak\n", g_live);
        fflush(stdout);
        _Exit(1);
    }
}

inline int done(const char* name)
{
    atexit(check_leaks_at_exit);
    printf("%s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", name);
    return g_failures ? 1 : 0;
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 31)) return nullptr;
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

// An emitter that spawns nothing until given a rate or a burst.
inline ages_vfx_emitter_desc emitter()
{
    ages_vfx_emitter_desc d;
    memset(&d, 0, sizeof(d));
    d.max_particles = 4096;
    d.spawn_probability = 1.0f;
    d.loop_duration = 1.0f;
    d.lifetime_min = d.lifetime_max = 10.0f;
    d.mass_min = d.mass_max = 1.0f;
    for (int i = 0; i < 4; ++i) d.color_min[i] = d.color_max[i] = 1.0f;
    for (int i = 0; i < 2; ++i) d.size_min[i] = d.size_max[i] = 1.0f;
    for (int i = 0; i < 3; ++i) d.mesh_scale_min[i] = d.mesh_scale_max[i] = 1.0f;
    d.shape.axis[2] = 1.0f;
    d.cone_axis[2] = 1.0f;
    d.facing_axis[2] = 1.0f;
    d.color_curve = d.size_curve = d.size_speed_curve = d.mesh_scale_curve = AGES_VFX_NO_CURVE;
    d.sub_images_x = d.sub_images_y = 1;
    for (int i = 0; i < 3; ++i) {
        d.bounds_min[i] = -10.0f;
        d.bounds_max[i] = 10.0f;
    }
    return d;
}

inline ages_vfx_burst burst(float time, uint32_t count, uint32_t loop_limit = 0)
{
    ages_vfx_burst b = {time, count, count, loop_limit, 1.0f, 0};
    return b;
}

struct Effect {
    std::vector<ages_vfx_emitter_desc> emitters;
    std::vector<ages_vfx_burst> bursts;
    std::vector<ages_vfx_curve> curves;

    // Adds an emitter with its own bursts.
    Effect& add(ages_vfx_emitter_desc d, std::vector<ages_vfx_burst> own = {})
    {
        d.first_burst = uint32_t(bursts.size());
        d.burst_count = uint32_t(own.size());
        bursts.insert(bursts.end(), own.begin(), own.end());
        emitters.push_back(d);
        return *this;
    }

    std::vector<uint8_t> blob() const
    {
        auto align16 = [](size_t n) { return (n + 15) & ~size_t(15); };
        ages_vfx_effect_blob_header h;
        memset(&h, 0, sizeof(h));
        h.magic = AGES_VFX_BLOB_MAGIC;
        h.version = AGES_VFX_BLOB_VERSION;
        h.emitter_count = uint32_t(emitters.size());
        h.emitter_stride = sizeof(ages_vfx_emitter_desc);
        h.burst_count = uint32_t(bursts.size());
        h.curve_count = uint32_t(curves.size());
        size_t at = align16(sizeof(h));
        h.emitters_offset = uint32_t(at);
        at = align16(at + emitters.size() * sizeof(ages_vfx_emitter_desc));
        h.bursts_offset = uint32_t(at);
        at = align16(at + bursts.size() * sizeof(ages_vfx_burst));
        h.curves_offset = uint32_t(at);
        at = align16(at + curves.size() * sizeof(ages_vfx_curve));
        h.total_size = uint32_t(at);
        std::vector<uint8_t> out(at, 0);
        auto put = [&out](size_t offset, const void* p, size_t n) {
            if (n) memcpy(out.data() + offset, p, n);
        };
        put(h.emitters_offset, emitters.data(), emitters.size() * sizeof(ages_vfx_emitter_desc));
        put(h.bursts_offset, bursts.data(), bursts.size() * sizeof(ages_vfx_burst));
        put(h.curves_offset, curves.data(), curves.size() * sizeof(ages_vfx_curve));
        uint32_t hash = 2166136261u;  // FNV-1a of everything after the header
        for (size_t i = sizeof(h); i < out.size(); ++i) hash = (hash ^ out[i]) * 16777619u;
        h.content_hash = hash;
        put(0, &h, sizeof(h));
        return out;
    }
};

struct Plugin {
    ages_space space = {};
    ages_host_api api = {};
    const ages_plugin_desc* desc = nullptr;
    const ages_vfx_api* vfx = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_vfx_world world = {};
    ages_vfx_frame_stats stats = {};
    uint32_t frame = 0;

    explicit Plugin(uint32_t max_instances = 0, bool create_world = true)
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
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        vfx = static_cast<const ages_vfx_api*>(desc->api);
        CHECK(desc->init(&api, &ctx) == AGES_OK);
        if (create_world) {
            ages_vfx_world_desc wd = {};
            wd.size = sizeof(wd);
            wd.version = AGES_VFX_WORLD_DESC_VERSION;
            wd.max_instances = max_instances;
            CHECK(vfx->world_create(ctx, &wd, &world) == AGES_OK);
        }
    }
    Plugin(const Plugin&) = delete;
    ~Plugin() { desc->shutdown(ctx); }

    ages_result add_effect(uint32_t id, const std::vector<uint8_t>& blob)
    {
        const ages_cview view = {blob.data(), uint64_t(blob.size()), 1, 0};
        return vfx->effect_register(ctx, id, &view);
    }

    static ages_vfx_instance_desc instance_desc(uint32_t effect, uint32_t seed)
    {
        ages_vfx_instance_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_VFX_INSTANCE_DESC_VERSION;
        d.effect_id = effect;
        d.seed = seed;
        d.transform.rot = {0, 0, 0, 1};
        d.transform.scale = {1, 1, 1};
        return d;
    }

    ages_vfx_instance spawn(const ages_vfx_instance_desc& d)
    {
        ages_vfx_instance out = {};
        CHECK(vfx->instance_create(ctx, world, &d, &out) == AGES_OK);
        return out;
    }
    ages_vfx_instance spawn(uint32_t effect, uint32_t seed = 1) { return spawn(instance_desc(effect, seed)); }

    void step(float dt, int count = 1)
    {
        for (int i = 0; i < count; ++i) {
            ages_vfx_frame_input in = {sizeof(in), AGES_VFX_FRAME_INPUT_VERSION, dt, frame++};
            stats = {};
            stats.size = sizeof(stats);
            stats.version = AGES_VFX_FRAME_STATS_VERSION;
            CHECK(vfx->world_step(ctx, world, &in, &stats) == AGES_OK);
        }
    }

    std::vector<ages_vfx_batch> batches()
    {
        std::vector<ages_vfx_batch> b(stats.batch_count);
        std::vector<ages_vfx_spawn_group> g(stats.group_count);
        std::vector<ages_vfx_batch_constants> c(stats.batch_count);
        ages_view bv = {b.data(), b.size(), sizeof(ages_vfx_batch), 0};
        ages_view gv = {g.data(), g.size(), sizeof(ages_vfx_spawn_group), 0};
        ages_view cv = {c.data(), c.size(), sizeof(ages_vfx_batch_constants), 0};
        if (stats.batch_count) CHECK(vfx->world_batches(ctx, world, &bv, &gv, &cv) == AGES_OK);
        return b;
    }

    // All particles of all batches, each batch simulated in ranges of `chunk` slots.
    std::vector<ages_vfx_particle> particles(uint32_t chunk = 1u << 20)
    {
        std::vector<ages_vfx_particle> all;
        const std::vector<ages_vfx_batch> b = batches();
        for (uint32_t i = 0; i < b.size(); ++i) {
            for (uint32_t at = 0; at < b[i].slot_count; at += chunk) {
                const uint32_t n = b[i].slot_count - at < chunk ? b[i].slot_count - at : chunk;
                std::vector<ages_vfx_particle> p(n);
                ages_view view = {p.data(), p.size(), sizeof(ages_vfx_particle), 0};
                uint32_t written = 0;
                CHECK(vfx->batch_simulate(ctx, world, i, at, n, &view, &written) == AGES_OK);
                CHECK(written <= n);
                all.insert(all.end(), p.begin(), p.begin() + (written <= n ? written : 0));
            }
        }
        return all;
    }

    static ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
    {
        std::vector<uint8_t>* v = static_cast<std::vector<uint8_t>*>(user);
        const uint8_t* p = static_cast<const uint8_t*>(data);
        v->insert(v->end(), p, p + size);
        return AGES_OK;
    }
    std::vector<uint8_t> save()
    {
        std::vector<uint8_t> out;
        const ages_writer w = {&out, append};
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return out;
    }
};

inline bool same(const std::vector<ages_vfx_particle>& a, const std::vector<ages_vfx_particle>& b)
{
    return a.size() == b.size() && (a.empty() || !memcmp(a.data(), b.data(), a.size() * sizeof(a[0])));
}

// xorshift32, for the fuzz tests.
struct Rng {
    uint32_t s = 2463534242u;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
};

}  // namespace test
