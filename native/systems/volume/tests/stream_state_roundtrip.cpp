// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// End to end through the function table: cook, register, stream, build a frame,
// save, reload into a fresh context, save again, and check nothing leaks.
#include "volume_test.hpp"

using namespace volume_test;

namespace {

struct Frame {
    ages_volume_frame_output out = {};
    ages_volume_gpu_view view = {};
    ages_volume_gpu_instance instances[4] = {};
    ages_volume_gpu_light lights[4] = {};
    ages_volume_gpu_cache_update caches[4] = {};
};

void build(const ages_volume_api& api, ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_view view, Frame* f)
{
    ages_volume_light sun = {};
    sun.type = AGES_VOLUME_LIGHT_DIRECTIONAL;
    sun.direction[1] = 1.0f;
    sun.color[0] = sun.color[1] = sun.color[2] = 1.0f;
    ages_volume_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_VOLUME_FRAME_INPUT_VERSION;
    in.camera_forward.z = 1.0f;
    in.clip_flags = AGES_VOLUME_CLIP_DEPTH_ZERO_TO_ONE | AGES_VOLUME_CLIP_REVERSED_Z;
    // x' = x, y' = y, z' = near, w = z (reversed, infinite), column-major.
    in.camera_relative_to_clip[0] = 1.0f;
    in.camera_relative_to_clip[5] = 1.0f;
    in.camera_relative_to_clip[11] = 1.0f;
    in.camera_relative_to_clip[14] = 0.1f;
    in.viewport_width = 1280;
    in.viewport_height = 720;
    in.pre_exposure = 1.0f;
    in.near_plane = 0.1f;
    in.lights = ages_cview{&sun, 1, sizeof(sun), 0};
    f->out.size = sizeof(f->out);
    f->out.version = AGES_VOLUME_FRAME_OUTPUT_VERSION;
    const ages_view instances = {f->instances, 4, sizeof(f->instances[0]), 0};
    const ages_view lights = {f->lights, 4, sizeof(f->lights[0]), 0};
    const ages_view caches = {f->caches, 4, sizeof(f->caches[0]), 0};
    CHECK(api.view_build_frame(ctx, world, view, &in, &f->out, &f->view, &instances, &lights, &caches) == AGES_OK);
}

// One host frame of streaming (DESIGN section 5). Returns the number of loads.
uint32_t stream(const ages_volume_api& api, ages_plugin_ctx* ctx, ages_volume_world world)
{
    ages_volume_load_request requests[64];
    const ages_view out_requests = {requests, 64, sizeof(requests[0]), 0};
    uint32_t count = 0;
    CHECK(api.stream_update(ctx, world, &out_requests, &count) == AGES_OK);
    std::vector<ages_volume_load_result> results(count);
    for (uint32_t i = 0; i < count; ++i) results[i] = {requests[i].request_id, AGES_OK, 0};
    CHECK(api.stream_complete(ctx, world, results.data(), count) == AGES_OK);
    ages_volume_page_update updates[64];
    const ages_view out_updates = {updates, 64, sizeof(updates[0]), 0};
    uint32_t written = 0, remaining = 0;
    CHECK(api.collect_page_updates(ctx, world, &out_updates, &written, &remaining) == AGES_OK);
    CHECK(remaining == 0);
    return count;
}

Bytes save(const ages_plugin_desc& plugin, ages_plugin_ctx* ctx)
{
    Bytes blob;
    const ages_writer writer = {&blob, append};
    CHECK(plugin.state_save(ctx, &writer) == AGES_OK);
    return blob;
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
    const ages_cview metadata = {file.data(), file.size(), 1, 0};
    CHECK(api.asset_register(ctx, 7, &metadata) == AGES_OK);

    const ages_volume_world_desc wd = {sizeof(wd), AGES_VOLUME_WORLD_DESC_VERSION, 0, 0, 4096, 0};
    ages_volume_world world = {};
    CHECK(api.world_create(ctx, nullptr, &world) == AGES_ERR_INVALID_ARG);
    CHECK(api.world_create(ctx, &wd, &world) == AGES_OK);
    const ages_volume_pool_desc pd = {sizeof(pd), AGES_VOLUME_POOL_DESC_VERSION, AGES_VOLUME_FORMAT_FLOAT32,
                                      AGES_VOLUME_FORMAT_NONE, 1, 0, {4, 4, 4}, 0};
    ages_volume_pool pool = {};
    CHECK(api.pool_create(ctx, world, &pd, &pool) == AGES_OK);

    ages_volume_instance_desc id = {};
    id.size = sizeof(id);
    id.version = AGES_VOLUME_INSTANCE_DESC_VERSION;
    id.asset_id = 7;
    id.transform.rot.w = 1.0f;
    id.transform.pos.z = 5.0f;
    id.transform.scale.x = id.transform.scale.y = id.transform.scale.z = 1.0f;
    id.density_scale = 1.0f;
    id.albedo[0] = id.albedo[1] = id.albedo[2] = 1.0f;
    id.step_scale = 1.0f;
    id.flags = AGES_VOLUME_INSTANCE_VISIBLE;
    ages_volume_instance instance = {};
    CHECK(api.instance_create(ctx, world, &id, &instance) == AGES_OK);
    CHECK(api.instance_destroy(ctx, world, ages_volume_instance{12345}) == AGES_ERR_INVALID_HANDLE);

    const ages_volume_view_desc vd = {sizeof(vd), AGES_VOLUME_VIEW_DESC_VERSION, 0, 0};
    ages_volume_view view = {};
    CHECK(api.view_create(ctx, world, &vd, &view) == AGES_OK);

    // Nothing resident yet: the instance waits and asks for its tiles.
    Frame first;
    build(api, ctx, world, view, &first);
    CHECK(first.out.instance_count == 0 && first.out.waiting_count == 1);
    CHECK(stream(api, ctx, world) == 9);  // 8 tiles of mip 0 and 1 of mip 1

    Frame second;
    build(api, ctx, world, view, &second);
    CHECK(second.out.instance_count == 1 && second.out.light_count == 1);
    CHECK(second.instances[0].voxels.x == 32 && second.instances[0].voxels.w == 2);
    stream(api, ctx, world);

    const Bytes saved = save(*plugin, ctx);
    CHECK(plugin->state_load(ctx, saved.data(), saved.size()) == AGES_ERR_STATE);
    plugin->shutdown(ctx);
    CHECK(host.live == 0);

    ctx = nullptr;
    CHECK(plugin->init(&host.api, &ctx) == AGES_OK);
    CHECK(api.asset_register(ctx, 7, &metadata) == AGES_OK);
    CHECK(plugin->state_load(ctx, saved.data(), saved.size() / 2) != AGES_OK);
    CHECK(plugin->state_load(ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(save(*plugin, ctx) == saved);
    Frame third;
    build(api, ctx, world, view, &third);
    CHECK(third.out.instance_count == 1);
    plugin->shutdown(ctx);
    CHECK(host.live == 0);
    return 0;
}
