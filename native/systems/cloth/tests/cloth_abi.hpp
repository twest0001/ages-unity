// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A context behind the real ABI table with a hand-built asset put straight into its
// registry, so instances, step and state can be tested without a cooked blob.
// The host is Z-up with centimetre units, so host values are the internal ones.
#ifndef AGES_CLOTH_TEST_ABI_HPP
#define AGES_CLOTH_TEST_ABI_HPP

#include <string.h>

#include "ages/ages_plugin.h"

#include "context.hpp"
#include "tests/cloth_sheet.hpp"
#include "tests/parallel_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace clt {

constexpr uint64_t kAssetId = 7;

inline ages_result AGES_CALL append_bytes(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& out = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out.insert(out.end(), p, p + size);
    return AGES_OK;
}

struct AbiCloth {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_cloth_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    Sheet sheet;
    std::vector<BoneInfluence> influences;
    uint32_t bone_name = 1;
    uint32_t bone_map = 0;
    RigidTransform3 inverse_bind = RigidTransform3::identity();
    ages_cloth_config config = {};
    std::vector<ages_cloth_instance> instances;
    std::vector<ages_cloth_step_item> items;
    std::vector<ages_cloth_step_result> results;
    std::vector<ages_transform> bones;

    // Pins the two top corners unless `pinned` is false. `hash` is the asset's content hash.
    AbiCloth(int n, Real spacing, bool pinned = true, uint64_t hash = 1, bool with_asset = true) : sheet(n, spacing)
    {
        host.space.up = ages_vec3{0, 0, 1};
        host.space.meters_per_unit = 0.01f;
        host.api.parallel_for = test_parallel_for;
        if (pinned) {
            sheet.pin(0);
            sheet.pin(n - 1);
        }
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc && desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_cloth_api*>(desc->api);
        config.size = sizeof config;
        config.version = AGES_CLOTH_CONFIG_VERSION;
        CHECK(api->config_default(ctx, &config) == AGES_OK);
        if (with_asset) add_asset(hash);
    }
    ~AbiCloth() { desc->shutdown(ctx); }

    void add_asset(uint64_t hash)
    {
        const LodView& lod = sheet.finish();
        BoneInfluence one = {};
        one.weights[0] = 1;
        one.count = 1;
        influences.assign(size_t(lod.particle_count), one);
        sheet.lod.influences = {influences.data(), lod.particle_count};

        AssetEntry* e = ctx->host.create<AssetEntry>();
        CHECK(e);
        memset(static_cast<void*>(e), 0, sizeof *e);
        e->id = kAssetId;
        e->kind = AGES_CLOTH_BLOB_ASSET;
        e->size = sizeof(BlobHeader);
        e->data = static_cast<uint8_t*>(ctx->host.alloc_bytes(sizeof(BlobHeader), 16, AGES_MEM_ASSET));
        CHECK(e->data);
        e->owned = 1;
        BlobHeader h = {};
        h.kind = AGES_CLOTH_BLOB_ASSET;
        h.version = kBlobVersion;
        h.size = sizeof h;
        h.lod_count = 1;
        h.content_hash = hash;
        memcpy(e->data, &h, sizeof h);
        e->asset.header = reinterpret_cast<const BlobHeader*>(e->data);
        e->asset.config = &config;
        e->asset.bone_names = {&bone_name, 1};
        e->asset.inverse_bind_poses = {&inverse_bind, 1};
        e->asset.lod_count = 1;
        e->asset.lods[0] = sheet.lod;
        CHECK(ctx->assets.push(e));
    }

    void spawn(int count)
    {
        for (int i = 0; i < count; ++i) {
            ages_cloth_instance_desc d = {};
            d.size = sizeof d;
            d.version = AGES_CLOTH_DESC_VERSION;
            d.asset_id = kAssetId;
            d.bone_map = &bone_map;
            d.bone_count = 1;
            ages_cloth_instance out = {};
            CHECK(api->instance_create(ctx, &d, &out) == AGES_OK);
            instances.push_back(out);

            ages_cloth_step_item item = {};
            item.instance = out;
            item.component_to_world = identity();
            item.gravity = ages_vec3{0, 0, -980.665f};
            item.dt = 1.f / 60.f;
            item.bone_offset = uint32_t(bones.size());
            item.velocity_scale = 1;
            items.push_back(item);
            bones.push_back(identity());
        }
        results.resize(items.size());
    }
    static ages_transform identity()
    {
        ages_transform t = {};
        t.rot.w = 1;
        t.scale = ages_vec3{1, 1, 1};
        return t;
    }

    ages_cloth_step_frame frame(float max_dt = 1.f / 30.f)
    {
        ages_cloth_step_frame f = {};
        f.size = sizeof f;
        f.version = AGES_CLOTH_DESC_VERSION;
        f.items = items.data();
        f.item_count = uint32_t(items.size());
        f.bones = bones.data();
        f.bone_total = bones.size();
        f.results = results.data();
        f.max_dt = max_dt;
        return f;
    }
    void step(float max_dt = 1.f / 30.f)
    {
        const ages_cloth_step_frame f = frame(max_dt);
        CHECK(api->step(ctx, &f) == AGES_OK);
    }
    Instance& sim(int i) { return ctx->find_instance(instances[size_t(i)].id)->sim; }
    std::vector<uint8_t> save()
    {
        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, append_bytes};
        CHECK(desc->state_save(ctx, &writer) == AGES_OK);
        return blob;
    }
};

}  // namespace clt

#endif
