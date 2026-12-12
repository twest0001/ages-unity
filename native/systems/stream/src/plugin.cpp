// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin descriptor and function table of the `stream` system library.
// Arguments are checked here; the work is in layout, world, update and state.
#include <string.h>

#include "src/context.hpp"
#include "src/gen.hpp"

namespace ages {
namespace stream {

Layout* find_layout(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    for (Layout* l : ctx->layouts)
        if (l->asset_id == asset_id) return l;
    return nullptr;
}

World* new_world(ages_plugin_ctx* ctx, uint32_t slot, uint64_t id, Layout* layout)
{
    World* w = ctx->host.create<World>();
    if (!w) return nullptr;
    if (!w->init(ctx->host, &ctx->space, layout)) {
        ctx->host.destroy(w);
        return nullptr;
    }
    w->id = id;
    ++layout->users;
    ctx->worlds[slot] = w;
    return w;
}

void delete_world(ages_plugin_ctx* ctx, uint32_t slot)
{
    World* w = ctx->worlds[slot];
    if (!w) return;
    --w->layout->users;
    ctx->host.destroy(w);
    ctx->worlds[slot] = nullptr;
}

void clear_worlds(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < kMaxWorlds; ++i) delete_world(ctx, i);
    ctx->pool.clear();
}

namespace {

ages_result find_world(ages_plugin_ctx* ctx, ages_stream_world handle, World** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->pool.valid(handle.id)) return AGES_ERR_INVALID_HANDLE;
    *out = ctx->worlds[HandlePool::index(handle.id)];
    return *out ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

#define AGES_FIND_WORLD(w)                                  \
    World* w = nullptr;                                     \
    do {                                                    \
        const ages_result found = find_world(ctx, world, &w); \
        if (found < 0) return found;                        \
    } while (0)

ages_result AGES_CALL api_config_default(ages_plugin_ctx* ctx, ages_stream_config* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_config(out);
    return AGES_OK;
}

ages_result AGES_CALL api_generate(ages_plugin_ctx* ctx, const ages_stream_gen_input* in,
                                   ages_stream_gen_output* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return generate(ctx->host.api(), in, out);
}

ages_result AGES_CALL api_layout_cook(ages_plugin_ctx* ctx, const ages_stream_layout_desc* desc,
                                      const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return cook_layout(ctx->host, desc, out);
}

ages_result AGES_CALL api_layout_register(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob,
                                          uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    Space space = ctx->space;
    if (!ctx->space_ok) space = Space{{0, 1, 2}, {1.0f, 1.0f, 1.0f}};  // world_create refuses anyway
    Layout* loaded = nullptr;
    const ages_result r = load_layout(ctx->host, space, blob, blob_size, &loaded);
    if (r < 0) return r;
    loaded->asset_id = asset_id;
    for (Layout*& slot : ctx->layouts) {
        if (slot->asset_id != asset_id) continue;
        if (slot->users == 0) {
            ctx->host.destroy(slot);
            slot = loaded;
            return AGES_OK;
        }
        const bool same = slot->hash == loaded->hash;
        ctx->host.destroy(loaded);
        return same ? AGES_OK : AGES_ERR_STATE;
    }
    if (!ctx->layouts.push(loaded)) {
        ctx->host.destroy(loaded);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL api_layout_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->layouts.size(); ++i) {
        Layout* l = ctx->layouts[i];
        if (l->asset_id != asset_id) continue;
        if (l->users != 0) return AGES_ERR_STATE;
        ctx->host.destroy(l);
        ctx->layouts.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_world_create(ages_plugin_ctx* ctx, const ages_stream_world_desc* desc,
                                       ages_stream_world* out_world)
{
    if (!out_world) return AGES_ERR_INVALID_ARG;
    out_world->id = AGES_NULL_ID;
    if (!ctx || !desc || desc->size < sizeof(ages_stream_world_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1) return AGES_ERR_VERSION;
    ages_stream_config config;
    default_config(&config);
    if (desc->config) {
        const ages_result r = check_config(desc->config);
        if (r < 0) return r;
        config = *desc->config;
    }
    if (!ctx->space_ok) return AGES_ERR_UNSUPPORTED;
    Layout* layout = find_layout(ctx, desc->layout_asset_id);
    if (!layout) return AGES_ERR_NOT_FOUND;
    const uint64_t id = ctx->pool.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    World* w = new_world(ctx, HandlePool::index(id), id, layout);
    if (!w) {
        ctx->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->config = config;
    w->config.size = sizeof(ages_stream_config);
    w->config._pad0 = 0;
    out_world->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_world_destroy(ages_plugin_ctx* ctx, ages_stream_world world)
{
    AGES_FIND_WORLD(w);
    delete_world(ctx, HandlePool::index(world.id));
    ctx->pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL api_world_set_config(ages_plugin_ctx* ctx, ages_stream_world world,
                                           const ages_stream_config* config)
{
    AGES_FIND_WORLD(w);
    const ages_result r = check_config(config);
    if (r < 0) return r;
    if (w->in_update) return AGES_ERR_STATE;
    // `size` is the caller's; compare and store only the part this build knows.
    ages_stream_config next = *config;
    next.size = sizeof(ages_stream_config);
    next._pad0 = 0;
    if (memcmp(&next, &w->config, sizeof next) != 0) {
        w->config = next;
        ++w->config_epoch;
        w->full_refresh = true;
    }
    return AGES_OK;
}

ages_result AGES_CALL api_world_get_info(ages_plugin_ctx* ctx, ages_stream_world world,
                                         ages_stream_world_info* out)
{
    AGES_FIND_WORLD(w);
    if (!out || out->size < sizeof(ages_stream_world_info)) return AGES_ERR_INVALID_ARG;
    world_fill_info(*w, out);
    return AGES_OK;
}

ages_result AGES_CALL api_layers_set_state(ages_plugin_ctx* ctx, ages_stream_world world, ages_cview states)
{
    AGES_FIND_WORLD(w);
    return world_set_layers(w, states);
}

ages_result AGES_CALL api_layers_get_state(ages_plugin_ctx* ctx, ages_stream_world world, uint32_t first,
                                           ages_view out_states)
{
    AGES_FIND_WORLD(w);
    const uint32_t total = w->layer_effective.size();
    if (first > total || (out_states.count && (!out_states.data || out_states.stride < sizeof(int32_t))))
        return AGES_ERR_INVALID_ARG;
    uint8_t* out = static_cast<uint8_t*>(out_states.data);
    for (uint64_t i = 0; i < out_states.count && first + i < total; ++i) {
        const int32_t state = w->layer_effective[uint32_t(first + i)];
        memcpy(out + i * out_states.stride, &state, sizeof state);
    }
    return AGES_OK;
}

ages_result AGES_CALL api_cells_report(ages_plugin_ctx* ctx, ages_stream_world world, ages_cview reports)
{
    AGES_FIND_WORLD(w);
    return world_report(w, reports);
}

ages_result AGES_CALL api_update_begin(ages_plugin_ctx* ctx, ages_stream_world world,
                                       const ages_stream_frame* frame, ages_cview sources, ages_cview shapes,
                                       uint32_t* out_job_count)
{
    AGES_FIND_WORLD(w);
    return world_update_begin(w, frame, sources, shapes, out_job_count);
}

ages_result AGES_CALL api_update_range(ages_plugin_ctx* ctx, ages_stream_world world, uint32_t begin,
                                       uint32_t end, uint32_t)
{
    AGES_FIND_WORLD(w);
    return world_update_range(w, begin, end);
}

ages_result AGES_CALL api_update_end(ages_plugin_ctx* ctx, ages_stream_world world, ages_view commands,
                                     ages_stream_frame_result* out)
{
    AGES_FIND_WORLD(w);
    return world_update_end(w, commands, out);
}

ages_result AGES_CALL api_cells_read(ages_plugin_ctx* ctx, ages_stream_world world, uint32_t first,
                                     ages_view out_cells)
{
    AGES_FIND_WORLD(w);
    const uint32_t total = w->cells.size();
    if (first > total ||
        (out_cells.count && (!out_cells.data || out_cells.stride < sizeof(ages_stream_cell_runtime))))
        return AGES_ERR_INVALID_ARG;
    uint8_t* out = static_cast<uint8_t*>(out_cells.data);
    for (uint64_t i = 0; i < out_cells.count && first + i < total; ++i) {
        ages_stream_cell_runtime cell;
        world_read_cell(*w, uint32_t(first + i), &cell);
        memcpy(out + i * out_cells.stride, &cell, sizeof cell);
    }
    return AGES_OK;
}

ages_result AGES_CALL api_debug_snapshot(ages_plugin_ctx* ctx, ages_stream_world world, const ages_writer* out)
{
    AGES_FIND_WORLD(w);
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    return debug_snapshot(*w, out);
}

#undef AGES_FIND_WORLD

ages_result AGES_CALL plugin_init(const ages_host_api* api, ages_plugin_ctx** out)
{
    if (!api || !api->mem_alloc || !api->mem_free || !api->space || !out) return AGES_ERR_INVALID_ARG;
    *out = nullptr;
    const Host host(api);
    ages_plugin_ctx* ctx = host.create<ages_plugin_ctx>();
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    ctx->space_ok = ctx->space.init(*api->space);
    ctx->layouts.init(host, AGES_MEM_ASSET);
    ctx->pool.init(host, kMaxWorlds);
    *out = ctx;
    return AGES_OK;
}

void AGES_CALL plugin_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    clear_worlds(ctx);
    for (Layout* l : ctx->layouts) ctx->host.destroy(l);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL plugin_state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return state_save(ctx, out);
}

ages_result AGES_CALL plugin_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    return state_load(ctx, blob, blob_size);
}

ages_result AGES_CALL plugin_query(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    const struct {
        const char* key;
        int64_t value;
    } limits[] = {
        {"max_worlds", kMaxWorlds}, {"max_grids", kMaxGrids},   {"max_sources", kMaxSources},
        {"max_shapes", kMaxShapes}, {"max_layers", kMaxLayers}, {"max_cells", kMaxCells},
        {"layout_version", AGES_STREAM_LAYOUT_VERSION},
    };
    for (const auto& limit : limits) {
        if (strcmp(key, limit.key) != 0) continue;
        *out = limit.value;
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

const ages_stream_api kApi = {
    sizeof(ages_stream_api),
    AGES_STREAM_API_MINOR,
    api_config_default,
    api_generate,
    api_layout_cook,
    api_layout_register,
    api_layout_unregister,
    api_world_create,
    api_world_destroy,
    api_world_set_config,
    api_world_get_info,
    api_layers_set_state,
    api_layers_get_state,
    api_cells_report,
    api_update_begin,
    api_update_range,
    api_update_end,
    api_cells_read,
    api_debug_snapshot,
};

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    "stream",
    "ages stream 1.0",
    AGES_STREAM_API_MAJOR,
    AGES_STREAM_API_MINOR,
    AGES_STREAM_STATE_SCHEMA,
    1,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT,
    plugin_init,
    plugin_shutdown,
    plugin_state_save,
    plugin_state_load,
    plugin_query,
    &kApi,
};

}  // namespace
}  // namespace stream
}  // namespace ages

AGES_PLUGIN_ENTRY(stream)
{
    return host_abi_major == AGES_ABI_MAJOR ? &ages::stream::kDesc : nullptr;
}
