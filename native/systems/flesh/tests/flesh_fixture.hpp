// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A loaded plugin with the box asset registered and one instance, stepped through
// the function table.
#pragma once

#include "flesh_test.hpp"

namespace test {

constexpr uint64_t kAsset = 7;

struct World {
    Host& host;
    const ages_plugin_desc* desc = nullptr;
    const ages_flesh_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    std::vector<uint8_t> blob;
    ages_flesh_instance instance = {};
    ages_transform bone = {};
    ages_flesh_step_result result = {};
    float gravity = -9.81f; // host units/s^2, along y

    explicit World(Host& h) : host(h)
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        api = static_cast<const ages_flesh_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        bone.rot.w = 1;
        bone.scale = {1, 1, 1};
    }
    ~World()
    {
        if (ctx) desc->shutdown(ctx);
    }

    bool load_asset()
    {
        Box box;
        if (!box.build(host.core())) return false;
        const ages_writer w = writer(blob);
        if (api->asset_cook(ctx, &box.desc, &w) != AGES_OK) return false;
        return register_asset();
    }
    bool register_asset()
    {
        Aligned a(blob);
        return api->asset_register(ctx, kAsset, a.data(), a.size, 0) == AGES_OK;
    }
    bool create()
    {
        ages_flesh_instance_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_FLESH_DESC_VERSION;
        d.asset_id = kAsset;
        d.bone_count = 1;
        return api->instance_create(ctx, &d, &instance) == AGES_OK;
    }
    ages_result step(const ages_flesh_collider* colliders = nullptr, uint32_t collider_count = 0,
                     const float* activation = nullptr)
    {
        ages_flesh_step_item item = {};
        item.instance = instance;
        item.component_to_world.rot.w = 1;
        item.component_to_world.scale = {1, 1, 1};
        item.gravity = {0, gravity, 0};
        item.dt = 1.0f / 60.0f;
        item.collider_count = collider_count;
        item.velocity_scale = 1;
        item.activation_count = activation ? 1u : 0u;
        ages_flesh_step_frame frame = {};
        frame.size = sizeof(frame);
        frame.version = AGES_FLESH_DESC_VERSION;
        frame.items = &item;
        frame.item_count = 1;
        frame.bones = &bone;
        frame.bone_total = 1;
        frame.colliders = colliders;
        frame.collider_total = collider_count;
        frame.activations = activation;
        frame.activation_total = item.activation_count;
        frame.results = &result;
        frame.max_dt = 1.0f / 30.0f;
        return api->step(ctx, &frame);
    }
    std::vector<ages_vec3> positions()
    {
        ages_flesh_instance_info info = {};
        info.size = sizeof(info);
        info.version = AGES_FLESH_DESC_VERSION;
        CHECK(api->instance_info(ctx, instance, &info) == AGES_OK);
        std::vector<ages_vec3> p(info.vertex_count);
        ages_view v = {p.data(), p.size(), sizeof(ages_vec3), 0};
        CHECK(api->instance_read_vertices(ctx, instance, AGES_FLESH_SPACE_WORLD, &v) == AGES_OK);
        return p;
    }
};

inline float lowest(const std::vector<ages_vec3>& p)
{
    float y = 1e30f;
    for (const ages_vec3& v : p) y = fminf(y, v.y);
    return y;
}
inline float highest(const std::vector<ages_vec3>& p)
{
    float y = -1e30f;
    for (const ages_vec3& v : p) y = fmaxf(y, v.y);
    return y;
}

} // namespace test
