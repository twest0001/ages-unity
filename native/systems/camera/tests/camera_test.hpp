// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the camera tests: a leak-counting host in any space, checks, a small
// camera set and a one-view fixture that runs whole frames.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_camera.h"
#include "ages/core/blob.hpp"
#include "ages/epic/ages_camera_epic.h"

#ifndef M_PI // not part of ISO C++
#define M_PI 3.14159265358979323846
#endif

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

#define CHECK_NEAR(actual_, expected_, tolerance_)                                                         \
    do {                                                                                                   \
        const double va = (actual_), vb = (expected_);                                                     \
        if (!(fabs(va - vb) <= (tolerance_))) {                                                            \
            if (test::g_failures < 30)                                                                     \
                printf("  %s:%d: failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #actual_, va,        \
                       #expected_, vb);                                                                    \
            ++test::g_failures;                                                                            \
        }                                                                                                  \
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

inline int32_t AGES_CALL collect(void* user, const void* data, uint64_t size)
{
    std::vector<unsigned char>* out = static_cast<std::vector<unsigned char>*>(user);
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    out->insert(out->end(), bytes, bytes + size);
    return AGES_OK;
}
inline ages_writer writer(std::vector<unsigned char>& out)
{
    ages_writer w = {};
    w.user = &out;
    w.write = collect;
    return w;
}

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    // y_up_metres false: right-handed, Z up, centimetres.
    explicit Host(bool y_up_metres = true)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        if (y_up_metres) {
            space.up = {0, 1, 0};
            space.forward = {0, 0, 1};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_LEFT;
            space.meters_per_unit = 1.0f;
        } else {
            space.up = {0, 0, 1};
            space.forward = {0, 1, 0};
            space.right = {1, 0, 0};
            space.handedness = AGES_HANDED_RIGHT;
            space.meters_per_unit = 0.01f;
        }
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;

    // Metres (right, up, forward) -> host units.
    ages_vec3 point(float r, float u, float f) const
    {
        const float k = 1.0f / space.meters_per_unit;
        return {(r * space.right.x + u * space.up.x + f * space.forward.x) * k,
                (r * space.right.y + u * space.up.y + f * space.forward.y) * k,
                (r * space.right.z + u * space.up.z + f * space.forward.z) * k};
    }
    // Host position -> metres (right, up, forward).
    ages_vec3 scene(ages_vec3 p) const
    {
        const float k = space.meters_per_unit;
        const ages_vec3 r = space.right, u = space.up, f = space.forward;
        return {(p.x * r.x + p.y * r.y + p.z * r.z) * k, (p.x * u.x + p.y * u.y + p.z * u.z) * k,
                (p.x * f.x + p.y * f.y + p.z * f.z) * k};
    }
};

constexpr uint64_t kAsset = 7;

inline ages_camera_rig rig_of(const char* name, int32_t layer, uint32_t first_node, uint32_t node_count)
{
    ages_camera_rig r = {};
    r.name = ages_name_id(name);
    r.layer = layer;
    r.first_node = first_node;
    r.node_count = node_count;
    return r;
}

// "near" (boom 3 m, the default), "far" (boom 6 m); a rule picks "far" while the
// context has the tag "far". Shared transition: linear, one second. Global rig
// "wall": same-frame collision. Shake "bump": 0.25 m up, 1 Hz, 2 s, no blends.
struct Set {
    std::vector<ages_camera_node> nodes;
    std::vector<ages_camera_rig> rigs;
    std::vector<ages_camera_transition> transitions;
    std::vector<ages_camera_shake_desc> shakes;
    std::vector<ages_camera_oscillator> oscillators;
    std::vector<ages_camera_rule> rules;

    Set(const Host& host, bool with_collision)
    {
        const float m = 1.0f / host.space.meters_per_unit;
        for (float length : {3.0f, 6.0f}) {
            ages_camera_node n = {};
            n.type = AGES_CAMERA_NODE_BOOM_ARM;
            n.p[2] = -length * m;
            nodes.push_back(n);
        }
        rigs.push_back(rig_of("near", AGES_CAMERA_LAYER_MAIN, 0, 1));
        rigs.push_back(rig_of("far", AGES_CAMERA_LAYER_MAIN, 1, 1));
        if (with_collision) {
            ages_camera_node n = {};
            n.type = AGES_CAMERA_NODE_COLLISION_PUSH;
            n.flags = AGES_CAMERA_COLLISION_SAME_FRAME;
            n.p[0] = 0.1f * m;
            n.query_mask = 1;
            nodes.push_back(n);
            rigs.push_back(rig_of("wall", AGES_CAMERA_LAYER_GLOBAL, 2, 1));
        }
        ages_camera_transition t = {};
        t.blend.type = AGES_CAMERA_BLEND_LINEAR;
        t.blend.duration = 1.0f;
        transitions.push_back(t);
        ages_camera_shake_desc s = {};
        s.name = ages_name_id("bump");
        s.oscillator_count = 1;
        s.play_space = AGES_CAMERA_PLAY_WORLD;
        s.duration = 2.0f;
        shakes.push_back(s);
        ages_camera_oscillator o = {};
        o.channel = AGES_CAMERA_CHANNEL_UP;
        o.amplitude = 0.25f * m;
        o.frequency = 1.0f;
        oscillators.push_back(o);
        ages_camera_rule rule = {};
        rule.required_tag = ages_name_id("far");
        rule.rig = ages_name_id("far");
        rules.push_back(rule);
    }

    ages_camera_set_desc desc() const
    {
        ages_camera_set_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_CAMERA_SET_DESC_VERSION;
        d.rigs = rigs.data();
        d.nodes = nodes.data();
        d.transitions = transitions.data();
        d.shakes = shakes.data();
        d.oscillators = oscillators.data();
        d.rules = rules.data();
        d.rig_count = uint32_t(rigs.size());
        d.node_count = uint32_t(nodes.size());
        d.transition_count = uint32_t(transitions.size());
        d.shake_count = uint32_t(shakes.size());
        d.oscillator_count = uint32_t(oscillators.size());
        d.rule_count = uint32_t(rules.size());
        d.shared_transition_count = uint32_t(transitions.size());
        d.default_rig = ages_name_id("near");
        return d;
    }
};

struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_camera_api* api = nullptr;
    ages_camera_view view = {};
    ages_camera_context context = {};
    std::vector<unsigned char> blob;
    float wall = -1.0f; // hit fraction answered to every sweep, < 0 = no wall

    explicit Fixture(bool y_up_metres = true, bool with_collision = false, bool populate = true) : host(y_up_metres)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_camera_api*>(desc->api);
        const Set set(host, with_collision);
        const ages_camera_set_desc d = set.desc();
        const ages_writer w = writer(blob);
        CHECK(api->set_cook(ctx, &d, &w) == AGES_OK);
        CHECK(register_blob(blob) == AGES_OK);
        if (!populate) return;
        ages_camera_view_desc vd = {};
        vd.size = sizeof(vd);
        vd.version = AGES_CAMERA_VIEW_DESC_VERSION;
        vd.aspect = 16.0f / 9.0f;
        CHECK(api->view_create(ctx, &vd, &view) == AGES_OK);
        ages_camera_context_desc cd = {};
        cd.size = sizeof(cd);
        cd.version = AGES_CAMERA_CONTEXT_DESC_VERSION;
        cd.asset_id = kAsset;
        cd.view = view;
        CHECK(api->context_create(ctx, &cd, &context) == AGES_OK);
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
        CHECK(g_live == 0 || nested);
    }
    Fixture(const Fixture&) = delete;
    bool nested = false; // another fixture is still alive

    int32_t register_blob(const std::vector<unsigned char>& bytes)
    {
        ages_cview v = {};
        v.data = bytes.data();
        v.count = bytes.size();
        v.stride = 1;
        return api->asset_register(ctx, kAsset, v);
    }

    void move(ages_vec3 position, const char* tag = nullptr)
    {
        ages_camera_context_input in = {};
        in.context = context;
        in.pivot.rot = {0, 0, 0, 1};
        in.pivot.pos = position;
        in.pivot.scale = {1, 1, 1};
        if (tag) {
            in.tag_count = 1;
            in.tags[0] = ages_name_id(tag);
        }
        CHECK(api->contexts_update(ctx, &in, 1) == AGES_OK);
    }

    ages_camera_pose frame(float dt)
    {
        const ages_camera_frame_view fv = {view, 16.0f / 9.0f, 0};
        CHECK(api->frame_begin(ctx, dt, &fv, 1) == AGES_OK);
        CHECK(api->evaluate_range(ctx, 0, 1) == AGES_OK);
        ages_camera_query queries[AGES_CAMERA_MAX_QUERIES];
        uint32_t n = 0;
        CHECK(api->queries_read(ctx, AGES_CAMERA_QUERY_SAME_FRAME, queries, AGES_CAMERA_MAX_QUERIES, &n) == AGES_OK);
        ages_camera_query_result results[AGES_CAMERA_MAX_QUERIES];
        for (uint32_t i = 0; i < n; ++i) results[i] = {queries[i].id, wall, wall >= 0.0f ? AGES_CAMERA_RESULT_HIT : 0u};
        CHECK(api->queries_submit(ctx, results, n) == AGES_OK);
        CHECK(api->resolve_range(ctx, 0, 1) == AGES_OK);
        ages_camera_pose pose = {};
        CHECK(api->frame_end(ctx, &pose, 1, nullptr, 0, nullptr) == AGES_OK);
        return pose;
    }

    std::vector<unsigned char> save()
    {
        std::vector<unsigned char> out;
        const ages_writer w = writer(out);
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return out;
    }
};

} // namespace test
