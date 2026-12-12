// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track C: the plugin descriptor, function table and object lifetimes.
#include <math.h>

#include "volume_context.hpp"

namespace ages {
namespace volume {

World* world_new(Context& c)
{
    World* w = c.host.create<World>();
    if (!w) return nullptr;
    w->instance_ids.init(c.host, AGES_VOLUME_MAX_INSTANCES);
    w->instances.init(c.host);
    w->view_ids.init(c.host, AGES_VOLUME_MAX_VIEWS);
    w->views.init(c.host);
    w->pool_ids.init(c.host, AGES_VOLUME_MAX_POOLS);
    for (uint32_t p = 0; p < AGES_VOLUME_MAX_POOLS; ++p) w->pools[p].slots.init(c.host);
    w->bindings.init(c.host);
    w->page_values.init(c.host);
    w->page_dirty.init(c.host);
    w->page_is_dirty.init(c.host);
    w->demand.init(c.host);
    w->cache_regions.init(c.host);
    return w;
}

void world_free(Context& c, World* w)
{
    if (!w) return;
    world_release_streaming(c, *w);
    c.host.destroy(w);
}

void worlds_clear(Context& c)
{
    for (uint32_t i = 0; i < c.worlds.size(); ++i) world_free(c, c.worlds[i]);
    c.worlds.clear();
    c.world_ids.clear();
}

bool instance_sanitize(ages_volume_instance_desc& d)
{
    ages_transform& t = d.transform;
    const float values[] = {t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.pos.x, t.pos.y, t.pos.z,
                            t.scale.x, t.scale.y, t.scale.z, d.density_scale, d.emission_scale, d.phase_g, d.frame,
                            d.albedo[0], d.albedo[1], d.albedo[2], d.temperature_scale, d.emission_color[0],
                            d.emission_color[1], d.emission_color[2], d.temperature_bias, d.step_scale};
    if (!is_finite(values, sizeof(values) / sizeof(values[0]))) return false;
    const float q = sqrtf(t.rot.x * t.rot.x + t.rot.y * t.rot.y + t.rot.z * t.rot.z + t.rot.w * t.rot.w);
    if (!(q > 1e-6f) || !isfinite(q)) return false;
    t.rot.x /= q; t.rot.y /= q; t.rot.z /= q; t.rot.w /= q;
    if (fabsf(t.scale.x) < 1e-8f || fabsf(t.scale.y) < 1e-8f || fabsf(t.scale.z) < 1e-8f) return false;
    auto at_least = [](float v, float lo) { return v < lo ? lo : v; };
    d.density_scale = at_least(d.density_scale, 0.0f);
    d.emission_scale = at_least(d.emission_scale, 0.0f);
    d.phase_g = d.phase_g < -0.99f ? -0.99f : (d.phase_g > 0.99f ? 0.99f : d.phase_g);
    d.frame = d.frame > float(AGES_VOLUME_MAX_FRAMES) * 1024.0f ? 0.0f : at_least(d.frame, 0.0f);
    for (uint32_t i = 0; i < 3; ++i) {
        d.albedo[i] = at_least(d.albedo[i], 0.0f);
        d.emission_color[i] = at_least(d.emission_color[i], 0.0f);
    }
    d.step_scale = d.step_scale < 0.1f ? 0.1f : (d.step_scale > 16.0f ? 16.0f : d.step_scale);
    return true;
}

namespace {

#define WORLD(w)                                                   \
    if (!ctx) return AGES_ERR_INVALID_ARG;                         \
    World* w = nullptr;                                            \
    if (world_get(ctx->c, world, &w) != AGES_OK) return AGES_ERR_INVALID_HANDLE

ages_result AGES_CALL api_quality_preset(ages_plugin_ctx* ctx, int32_t preset, ages_volume_quality* out)
{
    if (!ctx || !out || out->size < 8u || out->version != AGES_VOLUME_QUALITY_VERSION) return AGES_ERR_INVALID_ARG;
    ages_volume_quality q;
    const ages_result r = quality_preset(preset, &q);
    if (r != AGES_OK) return r;
    q.size = out->size < sizeof(q) ? out->size : uint32_t(sizeof(q));
    memcpy(out, &q, q.size);
    return AGES_OK;
}

ages_result AGES_CALL api_builder_create(ages_plugin_ctx* ctx, const ages_volume_builder_desc* desc,
                                         ages_volume_builder* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_volume_builder_desc d = {};
    const ages_result r = copy_block(&d, sizeof(d), desc, 132u, AGES_VOLUME_BUILDER_DESC_VERSION);
    return r != AGES_OK ? r : builder_create(ctx->c, d, out);
}

ages_result AGES_CALL api_builder_destroy(ages_plugin_ctx* ctx, ages_volume_builder builder)
{
    return ctx ? builder_destroy(ctx->c, builder) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_builder_add_voxels(ages_plugin_ctx* ctx, ages_volume_builder builder, uint32_t frame,
                                             uint32_t texture, const ages_volume_box* box, const ages_cview* voxels)
{
    if (!ctx || !box || !voxels) return AGES_ERR_INVALID_ARG;
    return builder_add_voxels(ctx->c, builder, frame, texture, *box, *voxels);
}

ages_result AGES_CALL api_builder_finish(ages_plugin_ctx* ctx, ages_volume_builder builder, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    return builder_finish(ctx->c, builder, *out);
}

ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, uint64_t id, const ages_cview* metadata)
{
    if (!ctx || !metadata) return AGES_ERR_INVALID_ARG;
    return asset_register(ctx->c, id, *metadata);
}

ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    return ctx ? asset_unregister(ctx->c, id) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_asset_info(ages_plugin_ctx* ctx, uint64_t id, ages_volume_asset_info* out)
{
    if (!ctx || !out || out->size < 8u || out->version != AGES_VOLUME_ASSET_INFO_VERSION) return AGES_ERR_INVALID_ARG;
    const Asset* a = asset_find(ctx->c, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    ages_volume_asset_info info = a->info;
    info.size = out->size < sizeof(info) ? out->size : uint32_t(sizeof(info));
    memcpy(out, &info, info.size);
    return AGES_OK;
}

ages_result AGES_CALL api_world_create(ages_plugin_ctx* ctx, const ages_volume_world_desc* desc, ages_volume_world* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    ages_volume_world_desc d = {};
    const ages_result r = copy_block(&d, sizeof(d), desc, sizeof(d), AGES_VOLUME_WORLD_DESC_VERSION);
    if (r != AGES_OK) return r;
    if (d.max_instances > AGES_VOLUME_MAX_INSTANCES || d.max_pools > AGES_VOLUME_MAX_POOLS || d.flags != 0 ||
        d.page_buffer_entries < 1 || d.page_buffer_entries > (1u << 26))
        return AGES_ERR_INVALID_ARG;
    if (!d.max_instances) d.max_instances = AGES_VOLUME_MAX_INSTANCES;
    if (!d.max_pools) d.max_pools = AGES_VOLUME_MAX_POOLS;

    Context& c = ctx->c;
    if (c.world_ids.size() >= AGES_VOLUME_MAX_WORLDS) return AGES_ERR_STATE;
    World* w = world_new(c);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->desc = d;
    quality_preset(AGES_VOLUME_PRESET_DESKTOP, &w->quality);
    const uint64_t id = c.world_ids.alloc();
    if (id == AGES_NULL_ID ||
        (HandlePool::index(id) >= c.worlds.size() && !c.worlds.resize(HandlePool::index(id) + 1u))) {
        if (id != AGES_NULL_ID) c.world_ids.free(id);
        world_free(c, w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c.worlds[HandlePool::index(id)] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_world_destroy(ages_plugin_ctx* ctx, ages_volume_world world)
{
    WORLD(w);
    world_free(ctx->c, w);
    ctx->c.worlds[HandlePool::index(world.id)] = nullptr;
    ctx->c.world_ids.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL api_world_set_quality(ages_plugin_ctx* ctx, ages_volume_world world,
                                            const ages_volume_quality* quality)
{
    WORLD(w);
    ages_volume_quality q = w->quality;
    const ages_result r = copy_block(&q, sizeof(q), quality, 72u, AGES_VOLUME_QUALITY_VERSION);
    if (r != AGES_OK) return r;
    if (!is_finite(&q.step_voxels, 1) || !is_finite(&q.shadow_step_voxels, 1) || !is_finite(&q.mip_bias, 1) ||
        !is_finite(&q.min_transmittance, 1))
        return AGES_ERR_INVALID_ARG;
    quality_clamp(q);
    w->quality = q;
    w->cache_layout_dirty = 1;
    return AGES_OK;
}

ages_result AGES_CALL api_pool_create(ages_plugin_ctx* ctx, ages_volume_world world, const ages_volume_pool_desc* desc,
                                      ages_volume_pool* out)
{
    WORLD(w);
    ages_volume_pool_desc d = {};
    const ages_result r = copy_block(&d, sizeof(d), desc, sizeof(d), AGES_VOLUME_POOL_DESC_VERSION);
    return r != AGES_OK ? r : pool_create(ctx->c, *w, d, out);
}

ages_result AGES_CALL api_pool_destroy(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_pool pool)
{
    WORLD(w);
    return pool_destroy(ctx->c, *w, pool);
}

ages_result AGES_CALL api_pool_info(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_pool pool,
                                    ages_volume_pool_info* out)
{
    WORLD(w);
    if (!out || out->size < sizeof(*out) || out->version != AGES_VOLUME_POOL_INFO_VERSION) return AGES_ERR_INVALID_ARG;
    return pool_info(*w, pool, out);
}

ages_result read_instance(const ages_volume_instance_desc* in, ages_volume_instance_desc* d)
{
    *d = {};
    const ages_result r = copy_block(d, sizeof(*d), in, sizeof(*d), AGES_VOLUME_INSTANCE_DESC_VERSION);
    if (r != AGES_OK) return r;
    return instance_sanitize(*d) ? AGES_OK : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_instance_create(ages_plugin_ctx* ctx, ages_volume_world world,
                                          const ages_volume_instance_desc* desc, ages_volume_instance* out)
{
    WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Instance inst = {};
    ages_result r = read_instance(desc, &inst.desc);
    if (r != AGES_OK) return r;
    if (w->instance_ids.size() >= w->desc.max_instances) return AGES_ERR_STATE;
    r = binding_acquire(ctx->c, *w, inst.desc.asset_id, &inst.binding);
    if (r != AGES_OK) return r;
    const uint64_t id = w->instance_ids.alloc();
    if (id == AGES_NULL_ID || (HandlePool::index(id) >= w->instances.size() &&
                               !w->instances.resize(HandlePool::index(id) + 1u))) {
        if (id != AGES_NULL_ID) w->instance_ids.free(id);
        binding_release(ctx->c, *w, inst.binding);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->instances[HandlePool::index(id)] = inst;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_instance_destroy(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_instance instance)
{
    WORLD(w);
    if (!w->instance_ids.valid(instance.id)) return AGES_ERR_INVALID_HANDLE;
    const Instance& inst = w->instances[HandlePool::index(instance.id)];
    frame_forget_instance(*w, instance.id);
    if (inst.binding != kNone) binding_release(ctx->c, *w, inst.binding);
    w->instance_ids.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL api_instances_update(ages_plugin_ctx* ctx, ages_volume_world world,
                                           const ages_volume_instance* instances,
                                           const ages_volume_instance_desc* descs, uint32_t count)
{
    WORLD(w);
    if (count && (!instances || !descs)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_volume_instance_desc d;
        ages_result r = w->instance_ids.valid(instances[i].id) ? read_instance(&descs[i], &d) : AGES_ERR_INVALID_HANDLE;
        if (r == AGES_OK) {
            Instance& inst = w->instances[HandlePool::index(instances[i].id)];
            if (d.asset_id != inst.desc.asset_id || inst.binding == kNone) {
                uint32_t binding = kNone;
                r = binding_acquire(ctx->c, *w, d.asset_id, &binding);
                if (r == AGES_OK) {
                    if (inst.binding != kNone) binding_release(ctx->c, *w, inst.binding);
                    inst.binding = binding;
                }
            }
            if (r == AGES_OK) inst.desc = d;
        }
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL api_view_create(ages_plugin_ctx* ctx, ages_volume_world world, const ages_volume_view_desc* desc,
                                      ages_volume_view* out)
{
    WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    View v = {};
    const ages_result r = copy_block(&v.desc, sizeof(v.desc), desc, sizeof(v.desc), AGES_VOLUME_VIEW_DESC_VERSION);
    if (r != AGES_OK) return r;
    const uint64_t id = w->view_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_STATE;
    if (HandlePool::index(id) >= w->views.size() && !w->views.resize(HandlePool::index(id) + 1u)) {
        w->view_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->views[HandlePool::index(id)] = v;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_view_destroy(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_view view)
{
    WORLD(w);
    return w->view_ids.free(view.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL api_view_build_frame(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_view view,
                                           const ages_volume_frame_input* input, ages_volume_frame_output* out,
                                           ages_volume_gpu_view* out_view, const ages_view* out_instances,
                                           const ages_view* out_lights, const ages_view* out_cache_updates)
{
    WORLD(w);
    if (!w->view_ids.valid(view.id)) return AGES_ERR_INVALID_HANDLE;
    if (!out || !out_view || !out_instances || !out_lights || !out_cache_updates || out->size < sizeof(*out) ||
        out->version != AGES_VOLUME_FRAME_OUTPUT_VERSION)
        return AGES_ERR_INVALID_ARG;
    ages_volume_frame_input in = {};
    const ages_result r = copy_block(&in, sizeof(in), input, sizeof(in), AGES_VOLUME_FRAME_INPUT_VERSION);
    if (r != AGES_OK) return r;
    // Instances whose asset was registered after a state load get their binding back.
    for (uint32_t i = 0; i < w->instance_ids.size(); ++i) {
        Instance& inst = w->instances[w->instance_ids.index_at(i)];
        if (inst.binding == kNone && binding_acquire(ctx->c, *w, inst.desc.asset_id, &inst.binding) != AGES_OK)
            inst.binding = kNone;
    }
    return view_build_frame(ctx->c, *w, w->views[HandlePool::index(view.id)], in, out, out_view, *out_instances,
                            *out_lights, *out_cache_updates);
}

ages_result AGES_CALL api_stream_update(ages_plugin_ctx* ctx, ages_volume_world world, const ages_view* out_requests,
                                        uint32_t* out_count)
{
    WORLD(w);
    return out_requests ? stream_update(ctx->c, *w, *out_requests, out_count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_stream_complete(ages_plugin_ctx* ctx, ages_volume_world world,
                                          const ages_volume_load_result* results, uint32_t count)
{
    WORLD(w);
    return stream_complete(ctx->c, *w, results, count);
}

ages_result AGES_CALL api_collect_page_updates(ages_plugin_ctx* ctx, ages_volume_world world,
                                               const ages_view* out_updates, uint32_t* out_count,
                                               uint32_t* out_remaining)
{
    WORLD(w);
    return out_updates ? collect_page_updates(*w, *out_updates, out_count, out_remaining) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL api_stats(ages_plugin_ctx* ctx, ages_volume_world world, ages_volume_stats* out)
{
    WORLD(w);
    if (!out || out->size < sizeof(*out) || out->version != AGES_VOLUME_STATS_VERSION) return AGES_ERR_INVALID_ARG;
    ages_volume_stats s = {};
    s.size = sizeof(s);
    s.version = AGES_VOLUME_STATS_VERSION;
    s.instances = w->instance_ids.size();
    s.views = w->view_ids.size();
    for (uint32_t i = 0; i < ctx->c.assets.size(); ++i) s.assets += ctx->c.assets[i] ? 1u : 0u;
    s.pools = w->pool_ids.size();
    s.evictions_last_update = w->evictions_last_update;
    s.bytes_requested_total = w->bytes_requested_total;
    for (uint32_t i = 0; i < w->pool_ids.size(); ++i) {
        const Pool& pool = w->pools[w->pool_ids.index_at(i)];
        const uint64_t bytes = uint64_t(AGES_VOLUME_TILE_STORED) * AGES_VOLUME_TILE_STORED * AGES_VOLUME_TILE_STORED;
        const uint64_t per_voxel =
            uint64_t(pool.desc.channels_a) * (pool.desc.format_a == 3 ? 4u : uint32_t(pool.desc.format_a)) +
            uint64_t(pool.desc.channels_b) * (pool.desc.format_b == 3 ? 4u : uint32_t(pool.desc.format_b));
        for (uint32_t k = 0; k < pool.slots.size(); ++k) {
            if (pool.slots[k].state == kSlotResident) ++s.resident_tiles;
            if (pool.slots[k].state == kSlotRequested) {
                ++s.pending_requests;
                s.pending_bytes += bytes * per_voxel;
            }
        }
    }
    for (uint32_t i = 0; i < w->bindings.size(); ++i) {
        const Binding* b = w->bindings[i];
        const Asset* a = b ? asset_find(ctx->c, b->asset_id) : nullptr;
        if (!a) continue;
        uint32_t pages = 0;
        for (uint32_t m = 0; m < a->info.mip_count; ++m) {
            uint32_t n = 1;
            for (uint32_t d = 0; d < 3; ++d) {
                const uint32_t v = (a->info.voxels[d] + (1u << m) - 1u) >> m;
                n *= (v + AGES_VOLUME_TILE_RES - 1u) / AGES_VOLUME_TILE_RES;
            }
            pages += n;
        }
        for (uint32_t f = 0; f < b->frame_base.size(); ++f)
            if (b->frame_base[f] != kNone) s.page_entries_used += pages;
    }
    *out = s;
    return AGES_OK;
}

const ages_volume_api kApi = {
    sizeof(ages_volume_api), AGES_VOLUME_API_MINOR,
    api_quality_preset,
    api_builder_create, api_builder_destroy, api_builder_add_voxels, api_builder_finish,
    api_asset_register, api_asset_unregister, api_asset_info,
    api_world_create, api_world_destroy, api_world_set_quality,
    api_pool_create, api_pool_destroy, api_pool_info,
    api_instance_create, api_instance_destroy, api_instances_update,
    api_view_create, api_view_destroy, api_view_build_frame,
    api_stream_update, api_stream_complete, api_collect_page_updates, api_stats,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || !host->space) return AGES_ERR_INVALID_ARG;
    if (!is_finite(&host->space->meters_per_unit, 1) || !(host->space->meters_per_unit > 0.0f))
        return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    Context& c = ctx->c;
    c.host = Host(host);
    c.asset_index.init(c.host);
    c.assets.init(c.host);
    c.world_ids.init(c.host, AGES_VOLUME_MAX_WORLDS);
    c.worlds.init(c.host);
    c.builder_ids.init(c.host, AGES_VOLUME_MAX_BUILDERS);
    c.builders.init(c.host);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->c.host;
    worlds_clear(ctx->c);
    builders_clear(ctx->c);
    assets_clear(ctx->c);
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_worlds")) *out = AGES_VOLUME_MAX_WORLDS;
    else if (!strcmp(key, "max_pools")) *out = AGES_VOLUME_MAX_POOLS;
    else if (!strcmp(key, "max_instances")) *out = AGES_VOLUME_MAX_INSTANCES;
    else if (!strcmp(key, "max_views")) *out = AGES_VOLUME_MAX_VIEWS;
    else if (!strcmp(key, "max_assets")) *out = AGES_VOLUME_MAX_ASSETS;
    else if (!strcmp(key, "gpu_instance_bytes")) *out = sizeof(ages_volume_gpu_instance);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "volume", AGES_BUILD_ID, AGES_VOLUME_API_MAJOR, AGES_VOLUME_API_MINOR,
    AGES_VOLUME_STATE_SCHEMA, AGES_VOLUME_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace volume
}  // namespace ages

AGES_PLUGIN_ENTRY(volume) { return host_abi_major == AGES_ABI_MAJOR ? &ages::volume::kDesc : nullptr; }
