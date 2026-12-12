// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the gi ctests: the library entry, a unit box and one planned frame.
#ifndef AGES_GI_TEST_HPP
#define AGES_GI_TEST_HPP

#include "../../sobj/tests/test_host.hpp"

#include "ages/ages_gi.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

// A unit box around the origin, wound so that cross(e1, e2) points outwards.
const ages_vec3 kBox[8] = {{-.5f, -.5f, -.5f}, {.5f, -.5f, -.5f}, {-.5f, .5f, -.5f}, {.5f, .5f, -.5f},
                           {-.5f, -.5f, .5f},  {.5f, -.5f, .5f},  {-.5f, .5f, .5f},  {.5f, .5f, .5f}};
const uint32_t kBoxIndices[36] = {0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4,
                                  2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6};

inline uint32_t build_box(const ages_gi_api& api, ages_plugin_ctx* ctx, ages_gi_card* cards)
{
    ages_gi_card_build_desc desc = {};
    desc.size = sizeof(desc);
    desc.version = AGES_GI_CARD_BUILD_VERSION;
    const ages_cview positions = {kBox, 8, sizeof(ages_vec3), 0};
    const ages_cview indices = {kBoxIndices, 36, sizeof(uint32_t), 0};
    const ages_view out = {cards, AGES_GI_MAX_CARDS_PER_MESH, sizeof(ages_gi_card), 0};
    uint32_t count = 0;
    CHECK(api.cards_build(ctx, &desc, &positions, &indices, &out, &count) == AGES_OK);
    return count;
}

struct Frame {
    ages_gi_frame_counts counts;
    std::vector<ages_gi_gpu_card> cards;
    std::vector<ages_gi_capture_request> captures;
    std::vector<uint32_t> direct, indirect, indirection, traces;
    std::vector<ages_gi_gpu_clipmap> clipmaps;
    std::vector<ages_gi_gpu_probe> probes;
};

template <class T>
ages_view view_of(std::vector<T>& v)
{
    return ages_view{v.data(), v.size(), sizeof(T), 0};
}

inline Frame run_frame(const ages_gi_api& api, ages_plugin_ctx* ctx, ages_gi_view view, double camera_x)
{
    Frame f = {};
    ages_gi_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_GI_FRAME_VERSION;
    in.camera_position[0] = camera_x;
    f.counts.size = sizeof(f.counts);
    f.counts.version = AGES_GI_FRAME_VERSION;
    CHECK(api.view_update(ctx, view, &in, nullptr, &f.counts) == AGES_OK);
    f.cards.resize(f.counts.card_count);
    f.captures.resize(f.counts.capture_count);
    f.direct.resize(f.counts.direct_count);
    f.indirect.resize(f.counts.indirect_count);
    f.clipmaps.resize(f.counts.clipmap_count);
    f.indirection.resize(f.counts.indirection_count);
    f.probes.resize(f.counts.probe_count);
    f.traces.resize(f.counts.probe_trace_count);
    ages_gi_frame_buffers b = {};
    b.size = sizeof(b);
    b.version = AGES_GI_FRAME_VERSION;
    b.cards = view_of(f.cards);
    b.captures = view_of(f.captures);
    b.direct = view_of(f.direct);
    b.indirect = view_of(f.indirect);
    b.clipmaps = view_of(f.clipmaps);
    b.indirection = view_of(f.indirection);
    b.probes = view_of(f.probes);
    b.probe_traces = view_of(f.traces);
    CHECK(api.view_write(ctx, view, &b) == AGES_OK);
    return f;
}

inline bool rects_overlap(const ages_gi_gpu_card& a, const ages_gi_gpu_card& b)
{
    const uint32_t ax = a.atlas_xy & 0xFFFF, ay = a.atlas_xy >> 16, aw = a.atlas_size & 0xFFFF, ah = a.atlas_size >> 16;
    const uint32_t bx = b.atlas_xy & 0xFFFF, by = b.atlas_xy >> 16, bw = b.atlas_size & 0xFFFF, bh = b.atlas_size >> 16;
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

// A context on `host`, or exit.
inline const ages_gi_api& open_gi(const ages_host_api* host, const ages_plugin_desc** desc, ages_plugin_ctx** ctx)
{
    *desc = ages_plugin_get(AGES_ABI_MAJOR);
    *ctx = nullptr;
    if (!*desc || (*desc)->init(host, ctx) != AGES_OK || !*ctx) {
        printf("AGES-FAIL gi.init\n");
        exit(1);
    }
    return *static_cast<const ages_gi_api*>((*desc)->api);
}

inline ages_gi_settings default_settings_of(const ages_gi_api& api, ages_plugin_ctx* ctx)
{
    ages_gi_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_GI_SETTINGS_VERSION;
    CHECK(api.default_settings(ctx, &s) == AGES_OK);
    return s;
}

// One instance of `cards` at x = `x` in `scene`.
inline ages_gi_instance add_instance(const ages_gi_api& api, ages_plugin_ctx* ctx, ages_gi_scene scene,
                                     ages_gi_mesh mesh, float x)
{
    ages_gi_instance_desc d = {};
    d.mesh = mesh;
    d.transform.rot.w = 1.0f;
    d.transform.pos.x = x;
    d.transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
    ages_gi_instance instance = {};
    CHECK(api.instances_create(ctx, scene, &d, 1, &instance) == AGES_OK);
    return instance;
}

inline ages_gi_mesh box_mesh(const ages_gi_api& api, ages_plugin_ctx* ctx)
{
    ages_gi_card cards[AGES_GI_MAX_CARDS_PER_MESH];
    const uint32_t count = build_box(api, ctx, cards);
    const ages_cview cv = {cards, count, sizeof(ages_gi_card), 0};
    ages_gi_mesh mesh = {};
    CHECK(api.mesh_register(ctx, &cv, &mesh) == AGES_OK);
    return mesh;
}

}  // namespace

#endif
