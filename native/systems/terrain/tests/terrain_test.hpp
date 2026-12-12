// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A plugin context with one 2 x 2 component terrain (16 vertices per subsection,
// 31 x 31 samples), driven through the public table only.
#ifndef AGES_TERRAIN_TEST_HPP
#define AGES_TERRAIN_TEST_HPP

#include <string.h>

#include <vector>

#include "ages/ages_terrain.h"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

constexpr uint64_t kAsset = 7;
constexpr uint32_t kSide = 31, kSamples = kSide * kSide;

inline ages_view view_of(void* data, uint64_t count, uint32_t stride) { return ages_view{data, count, stride, 0}; }
inline ages_cview cview_of(const void* data, uint64_t count, uint32_t stride) { return ages_cview{data, count, stride, 0}; }

struct Fixture {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_terrain_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_terrain_inst terrain = {};
    std::vector<uint16_t> heights;
    std::vector<uint8_t> weights;

    // z_up: right-handed Z-up axes; otherwise left-handed Y-up.
    explicit Fixture(bool z_up = true, bool create = true)
    {
        ages_space& s = host.space;
        s.right = {1, 0, 0};
        s.up = z_up ? ages_vec3{0, 0, 1} : ages_vec3{0, 1, 0};
        s.forward = z_up ? ages_vec3{0, 1, 0} : ages_vec3{0, 0, 1};
        s.handedness = z_up ? AGES_HANDED_RIGHT : AGES_HANDED_LEFT;
        s.meters_per_unit = 1.0f;
        // test_support leaves the fan-out null; foliage_simulate needs it.
        host.api.parallel_for = [](void*, uint32_t count, uint32_t, ages_range_fn fn, void* user) { fn(user, 0, count, 0); };
        host.api.worker_count = [](void*) -> uint32_t { return 1; };
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_terrain_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);

        heights.resize(kSamples);
        for (uint32_t y = 0; y < kSide; ++y)
            for (uint32_t x = 0; x < kSide; ++x) heights[y * kSide + x] = uint16_t(32768u + 16u * x + 8u * y + (x * y) % 5u);
        weights.assign(kSamples * 2u, 0);
        for (uint32_t i = 0; i < kSamples; ++i) weights[i] = 255;
        register_asset();
        if (create) make();
    }
    ~Fixture()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    void register_asset()
    {
        ages_terrain_asset_desc a = {};
        a.size = sizeof(a);
        a.version = AGES_TERRAIN_ASSET_DESC_VERSION;
        a.layout = {2, 2, 1, 16, 1.0f, 1.0f, 1.0f / 64.0f, 0};
        a.layer_count = 2;
        a.heights = cview_of(heights.data(), heights.size(), 2);
        a.weights = cview_of(weights.data(), weights.size(), 1);
        CHECK(api->asset_register(ctx, kAsset, &a) == AGES_OK);
    }
    void make()
    {
        ages_terrain_desc d = {};
        CHECK(api->default_terrain_desc(ctx, &d) == AGES_OK);
        d.asset_id = kAsset;
        CHECK(api->terrain_create(ctx, &d, &terrain) == AGES_OK);
    }
    ages_vec3 point(float right, float forward, float up) const
    {
        const ages_space& s = host.space;
        return {right * s.right.x + forward * s.forward.x + up * s.up.x,
                right * s.right.y + forward * s.forward.y + up * s.up.y,
                right * s.right.z + forward * s.forward.z + up * s.up.z};
    }
    float up_of(ages_vec3 v) const { return v.x * host.space.up.x + v.y * host.space.up.y + v.z * host.space.up.z; }
    ages_terrain_view_params params(float right, float forward, float up) const
    {
        ages_terrain_view_params p = {};
        p.size = sizeof(p);
        p.version = AGES_TERRAIN_VIEW_PARAMS_VERSION;
        p.position = point(right, forward, up);
        p.screen_multiple = 1.0f;
        p.lod_distance_scale = 1.0f;
        return p;
    }
    std::vector<uint16_t> read_heights()
    {
        std::vector<uint16_t> out(kSamples);
        const ages_terrain_rect all = {0, 0, kSide, kSide};
        const ages_view v = view_of(out.data(), out.size(), 2);
        CHECK(api->region_read(ctx, terrain, AGES_TERRAIN_REGION_HEIGHTS, 0, &all, &v) == AGES_OK);
        return out;
    }
    ages_terrain_brush brush(int32_t op, float right, float forward, float radius, float strength) const
    {
        ages_terrain_brush b = {};
        b.size = sizeof(b);
        b.version = AGES_TERRAIN_BRUSH_VERSION;
        b.op = op;
        b.center = point(right, forward, 0);
        b.radius = radius;
        b.falloff = 0.5f;
        b.strength = strength;
        return b;
    }
    std::vector<uint8_t> save()
    {
        std::vector<uint8_t> blob;
        const ages_writer w = {&blob, [](void* user, const void* data, uint64_t size) -> ages_result {
                                   auto* out = static_cast<std::vector<uint8_t>*>(user);
                                   const uint8_t* p = static_cast<const uint8_t*>(data);
                                   out->insert(out->end(), p, p + size);
                                   return AGES_OK;
                               }};
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return blob;
    }
};

} // namespace test

#endif
