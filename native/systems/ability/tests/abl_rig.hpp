// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the ability tests: a leak-counting host and a rig that drives the
// plugin through its public table (tags, assets, one world, drained events).
#pragma once

#include <stdio.h>
#include <stdlib.h>

#include <atomic>
#include <initializer_list>
#include <string>

#include "abl_builders.hpp"
#include "ages/ages_plugin.h"
#include "ages/tags_iface.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace abl {

inline int g_failures = 0;

#define CHECK(c)                                                                                 \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            if (abl::g_failures < 40) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);   \
            ++abl::g_failures;                                                                   \
        }                                                                                        \
    } while (0)

// Run one acceptance item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

struct Host {
    ages_space space = {};
    ages_host_api api = {};
    std::atomic<long> live{0};
    std::atomic<long> allocs{0};
    bool quiet = false;

    Host()
    {
        space.size = sizeof space;
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 0, 1};
        space.forward = {1, 0, 0};
        space.right = {0, -1, 0};
        space.handedness = AGES_HANDED_RIGHT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof api;
        api.version = AGES_HOST_API_VERSION;
        api.user = this;
        api.space = &space;
        api.mem_alloc = alloc_fn;
        api.mem_free = free_fn;
        api.log = log_fn;
        api.worker_count = workers_fn;
        api.time_ns = time_fn;
    }
    static void* AGES_CALL alloc_fn(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        Host* h = static_cast<Host*>(user);
        if (align < sizeof(void*)) align = sizeof(void*);
        if (size > (1ull << 30)) return nullptr;
        unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
        if (!raw) return nullptr;
        const uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
        reinterpret_cast<void**>(p)[-1] = raw;
        ++h->live;
        ++h->allocs;
        return reinterpret_cast<void*>(p);
    }
    static void AGES_CALL free_fn(void* user, void* p)
    {
        if (!p) return;
        --static_cast<Host*>(user)->live;
        free(static_cast<void**>(p)[-1]);
    }
    static void AGES_CALL log_fn(void* user, int32_t level, const char* system, const char* message)
    {
        if (!static_cast<Host*>(user)->quiet && level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, message);
    }
    static uint32_t AGES_CALL workers_fn(void*) { return 8; }
    static uint64_t AGES_CALL time_fn(void*) { return 0; }
};

inline ages_result AGES_CALL append_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* out = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

// An asset that is a header followed by one library blob (TAGS, CUE_ROUTES).
inline Bytes wrap_asset(int32_t kind, uint64_t id, const Bytes& body)
{
    ages_ab_asset_header h = {AGES_AB_ASSET_MAGIC, kind, 1, 0, id, sizeof(ages_ab_asset_header) + body.size()};
    Bytes out(sizeof h);
    memcpy(out.data(), &h, sizeof h);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

inline constexpr uint64_t kTagsAsset = 1;
inline constexpr uint64_t kRoutesAsset = 2;
inline constexpr uint64_t kSchema = 3;

inline uint32_t tag(const char* name) { return ages_tag_id(name); }
inline uint32_t name_id(const char* name) { return ages_name_id(name); }

// Dictionary and (with handlers) cue routes under "Cue", as assets.
inline std::vector<Bytes> tag_assets(Host& host, const std::vector<const char*>& names,
                                     const std::vector<const char*>& cue_handlers)
{
    std::vector<ages_tag_source> sources;
    for (const char* n : names) sources.push_back(ages_tag_source{n, 0, 0});
    ages::tags::Log log{ages::Host(&host.api), "test"};
    Bytes dict;
    const ages_writer out = {&dict, append_bytes};
    if (ages::tags::dictionary_build(sources.data(), uint32_t(sources.size()), 0, &out, log) < 0) abort();
    std::vector<Bytes> assets;
    assets.push_back(wrap_asset(AGES_AB_ASSET_TAGS, kTagsAsset, dict));
    if (cue_handlers.empty()) return assets;
    ages::tags::Dictionary view;
    if (view.load(dict.data(), dict.size()) < 0) abort();
    std::vector<uint32_t> handlers;
    for (const char* n : cue_handlers) handlers.push_back(ages_tag_id(n));
    Bytes routes;
    const ages_writer routes_out = {&routes, append_bytes};
    if (ages::tags::cue_routes_build(view, ages_tag_id("Cue"), handlers.data(), uint32_t(handlers.size()),
                                     ages::Host(&host.api), &routes_out) < 0)
        abort();
    assets.push_back(wrap_asset(AGES_AB_ASSET_CUE_ROUTES, kRoutesAsset, routes));
    return assets;
}

struct Rig {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_ability_api* api = nullptr;
    ages_ab_world world = {};
    std::vector<ages_ab_event> events;  // everything drained so far

    explicit Rig(const std::vector<const char*>& tag_names, const std::vector<const char*>& cue_handlers = {},
                 int32_t net_mode = AGES_AB_NET_STANDALONE)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        if (!desc || desc->init(&host.api, &ctx) < 0) abort();
        api = static_cast<const ages_ability_api*>(desc->api);
        for (const Bytes& b : tag_assets(host, tag_names, cue_handlers)) reg(b);
        ages_ab_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AB_WORLD_DESC_VERSION;
        d.net_mode = net_mode;
        d.flags = AGES_AB_WORLD_EVENTS_ALL_TAGS;
        d.seed = 1;
        if (api->world_create(ctx, &d, &world) < 0) abort();
    }
    ~Rig()
    {
        if (ctx) desc->shutdown(ctx);
        if (host.live != 0) {
            printf("  leak: %ld allocations left\n", host.live.load());
            ++g_failures;
        }
    }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void reg(const Bytes& blob) { CHECK(api->asset_register(ctx, blob.data(), blob.size()) == AGES_OK); }
    void link() { CHECK(api->assets_link(ctx, 0) == AGES_OK); }

    ages_ab_actor actor(std::initializer_list<uint32_t> tags = {}, int32_t role = AGES_AB_ROLE_AUTHORITY,
                        uint64_t schema_id = kSchema)
    {
        ages_ab_actor_desc d;
        memset(&d, 0, sizeof d);
        d.schema = schema_id;
        d.level = 1.0f;
        d.net_role = role;
        d.initial_tags = tag_set(tags);
        ages_ab_actor a = {0};
        CHECK(api->actors_create(ctx, world, &d, 1, &a) == AGES_OK);
        CHECK(a.id != 0);
        return a;
    }
    ages_ab_grant grant(ages_ab_actor a, uint64_t ability, int32_t input_id = -1, uint32_t flags = 0,
                        std::initializer_list<uint32_t> dynamic = {})
    {
        ages_ab_grant_desc d;
        memset(&d, 0, sizeof d);
        d.actor = a;
        d.def = ability;
        d.level = 1.0f;
        d.input_id = input_id;
        d.flags = flags;
        d.dynamic_tags = tag_set(dynamic);
        ages_ab_grant g = {0};
        CHECK(api->abilities_grant(ctx, world, &d, 1, &g) == AGES_OK);
        return g;
    }
    ages_ab_activate_result activate(ages_ab_grant g)
    {
        ages_ab_activate_req q;
        memset(&q, 0, sizeof q);
        q.mode = AGES_AB_ACTIVATE_BY_GRANT;
        q.grant = g;
        ages_ab_activate_result r = {};
        CHECK(api->abilities_try_activate(ctx, world, &q, 1, &r) == AGES_OK);
        return r;
    }
    ages_ab_can_activate can(ages_ab_grant g)
    {
        ages_ab_can_activate r = {};
        CHECK(api->abilities_can_activate(ctx, world, g, &r) == AGES_OK);
        return r;
    }
    ages_ab_apply_result apply(ages_ab_actor target, uint64_t effect, ages_ab_actor source = {0})
    {
        ages_ab_effect_spec s;
        memset(&s, 0, sizeof s);
        s.def = effect;
        s.target = target;
        s.source = source.id ? source : target;
        s.level = 1.0f;
        s.ability_level = 1.0f;
        ages_ab_apply_result r = {};
        CHECK(api->effects_apply(ctx, world, &s, 1, &r) == AGES_OK);
        return r;
    }
    float value(ages_ab_actor a, uint32_t attribute)
    {
        const ages_ab_attr_ref ref = {a, attribute, 0};
        float current = 0;
        CHECK(api->attributes_read(ctx, world, &ref, 1, &current, nullptr) == AGES_OK);
        return current;
    }
    int32_t tags(ages_ab_actor a, uint32_t id)
    {
        int32_t count = 0;
        CHECK(api->tags_count(ctx, world, a, id, &count) == AGES_OK);
        return count;
    }
    ages_ab_grant_info info(ages_ab_grant g)
    {
        ages_ab_grant_info i = {};
        i.size = sizeof i;
        if (api->grant_info(ctx, world, g, &i) < 0) i.def = 0;
        return i;
    }
    bool has(ages_ab_grant g) { return info(g).def != 0; }
    void step(float dt) { CHECK(api->frame_step(ctx, world, dt) == AGES_OK); }

    void drain()
    {
        const ages_ab_event* e = nullptr;
        uint64_t n = 0;
        CHECK(api->events_get(ctx, world, &e, &n) == AGES_OK);
        events.insert(events.end(), e, e + n);
        CHECK(api->events_consume(ctx, world, n) == AGES_OK);
    }
    // Drain, then count events of one kind (and, for cues, one cue event) since the last clear.
    int count(int32_t kind, int32_t i0 = -1)
    {
        drain();
        int n = 0;
        for (const ages_ab_event& e : events) n += e.kind == kind && (i0 < 0 || e.i0 == i0);
        return n;
    }
    void clear_events()
    {
        drain();
        events.clear();
    }
    Bytes save()
    {
        Bytes out;
        const ages_writer w = {&out, append_bytes};
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return out;
    }
};

}  // namespace abl
