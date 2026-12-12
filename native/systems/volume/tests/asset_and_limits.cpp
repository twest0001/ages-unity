// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Corrupt and truncated assets are rejected; a full pool or page buffer reports
// its own error; nothing leaks.
#include "volume_test.hpp"

using namespace volume_test;

namespace {

ages_volume_instance_desc instance_of(uint64_t asset)
{
    ages_volume_instance_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_VOLUME_INSTANCE_DESC_VERSION;
    d.asset_id = asset;
    d.transform.rot.w = 1.0f;
    d.transform.pos.z = 5.0f;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 1.0f;
    d.density_scale = 1.0f;
    d.step_scale = 1.0f;
    d.flags = AGES_VOLUME_INSTANCE_VISIBLE;
    return d;
}

ages_result register_bytes(const ages_volume_api& api, ages_plugin_ctx* ctx, uint64_t id, const Bytes& bytes,
                           uint64_t size)
{
    const ages_cview view = {bytes.data(), size, 1, 0};
    return api.asset_register(ctx, id, &view);
}

// A world with one view, one pool of `tiles` slots and an instance of each asset;
// returns what the first stream_update after a frame answers.
ages_result first_stream(const ages_volume_api& api, ages_plugin_ctx* ctx, uint32_t page_entries, uint32_t tiles,
                         uint32_t assets, uint32_t* out_count)
{
    const ages_volume_world_desc wd = {sizeof(wd), AGES_VOLUME_WORLD_DESC_VERSION, 0, 0, page_entries, 0};
    ages_volume_world world = {};
    CHECK(api.world_create(ctx, &wd, &world) == AGES_OK);
    const ages_volume_pool_desc pd = {sizeof(pd), AGES_VOLUME_POOL_DESC_VERSION, AGES_VOLUME_FORMAT_FLOAT32,
                                      AGES_VOLUME_FORMAT_NONE, 1, 0, {tiles, 1, 1}, 0};
    ages_volume_pool pool = {};
    CHECK(api.pool_create(ctx, world, &pd, &pool) == AGES_OK);
    for (uint32_t i = 0; i < assets; ++i) {
        const ages_volume_instance_desc d = instance_of(7 + i);
        ages_volume_instance instance = {};
        CHECK(api.instance_create(ctx, world, &d, &instance) == AGES_OK);
    }
    const ages_volume_view_desc vd = {sizeof(vd), AGES_VOLUME_VIEW_DESC_VERSION, 0, 0};
    ages_volume_view view = {};
    CHECK(api.view_create(ctx, world, &vd, &view) == AGES_OK);

    ages_volume_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_VOLUME_FRAME_INPUT_VERSION;
    in.camera_relative_to_clip[0] = in.camera_relative_to_clip[5] = in.camera_relative_to_clip[11] = 1.0f;
    in.camera_relative_to_clip[14] = 0.1f;
    in.viewport_width = 640;
    in.viewport_height = 360;
    in.near_plane = 0.1f;
    ages_volume_frame_output out = {};
    out.size = sizeof(out);
    out.version = AGES_VOLUME_FRAME_OUTPUT_VERSION;
    ages_volume_gpu_view gpu = {};
    const ages_view none = {nullptr, 0, 0, 0};
    CHECK(api.view_build_frame(ctx, world, view, &in, &out, &gpu, &none, &none, &none) == AGES_OK);
    CHECK(out.instance_count == 0);

    // With no room for records nothing is demanded, so build again with room.
    ages_volume_gpu_instance records[4] = {};
    const ages_view instances = {records, 4, sizeof(records[0]), 0};
    CHECK(api.view_build_frame(ctx, world, view, &in, &out, &gpu, &instances, &none, &none) == AGES_OK);
    ages_volume_load_request requests[64];
    const ages_view out_requests = {requests, 64, sizeof(requests[0]), 0};
    const ages_result r = api.stream_update(ctx, world, &out_requests, out_count);
    CHECK(api.world_destroy(ctx, world) == AGES_OK);
    return r;
}

}  // namespace

int main()
{
    TestHost host;
    host.space.meters_per_unit = 1.0f;
    const ages_plugin_desc* plugin = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(plugin != nullptr);
    const ages_volume_api& api = *static_cast<const ages_volume_api*>(plugin->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(plugin->init(&host.api, &ctx) == AGES_OK);
    const Bytes file = cook(api, ctx);

    CHECK(register_bytes(api, ctx, 7, file, 10) == AGES_ERR_CORRUPT_DATA);
    CHECK(register_bytes(api, ctx, 7, file, sizeof(ages_volume_file_header)) == AGES_ERR_CORRUPT_DATA);
    Bytes bad = file;
    bad[0] ^= 0xFF;
    CHECK(register_bytes(api, ctx, 7, bad, bad.size()) == AGES_ERR_CORRUPT_DATA);
    bad = file;
    bad[4] = 99;
    CHECK(register_bytes(api, ctx, 7, bad, bad.size()) == AGES_ERR_VERSION);
    // Any single corrupted metadata byte must be refused or accepted, never crash.
    ages_volume_file_header h;
    memcpy(&h, file.data(), sizeof(h));
    for (uint64_t i = 0; i < h.metadata_bytes; ++i) {
        bad = file;
        bad[i] ^= 0xFF;
        if (register_bytes(api, ctx, 9, bad, bad.size()) == AGES_OK) CHECK(api.asset_unregister(ctx, 9) == AGES_OK);
    }

    CHECK(register_bytes(api, ctx, 7, file, file.size()) == AGES_OK);
    CHECK(register_bytes(api, ctx, 8, file, file.size()) == AGES_OK);
    uint32_t count = 0;
    // One slot: the root loads and the finer tiles wait.
    CHECK(first_stream(api, ctx, 4096, 1, 1, &count) == AGES_OK && count == 1);
    // One slot, two volumes: the second root cannot fit.
    CHECK(first_stream(api, ctx, 4096, 1, 2, &count) == AGES_VOLUME_ERR_POOL_FULL && count == 1);
    // A page buffer too small for one frame's range.
    CHECK(first_stream(api, ctx, 4, 16, 1, &count) == AGES_VOLUME_ERR_PAGE_BUFFER_FULL && count == 0);

    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    return 0;
}
