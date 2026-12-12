// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plugin descriptor and function table. Argument checks live here; the work is
// in world.cpp, asset.cpp and the builder code (builder_api.hpp).
// State save/load is in state.cpp. Not written yet: caches (AGES_ERR_UNSUPPORTED).
#include <string.h>

#include "builder_api.hpp"
#include "context.hpp"

namespace ages::destruct {

namespace {

template <class T>
bool versioned(const T* d, uint32_t version)
{
    return d && d->size == sizeof(T) && d->version == version;
}

World* world_of(const ages_plugin_ctx* ctx, ages_destruct_world world)
{
    return ctx && ctx->world_ids.valid(world.id) ? ctx->worlds[HandlePool::index(world.id)] : nullptr;
}

#define AGES_WORLD(w)                              \
    World* w = world_of(ctx, world);               \
    if (!w) return AGES_ERR_INVALID_HANDLE

// Copies up to `capacity` of `count` items out (the list getter rule).
template <class T>
ages_result copy_list(const T* items, uint32_t count, T* out, uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = count;
    const uint32_t n = count < capacity ? count : capacity;
    if (n) memcpy(out, items, size_t(n) * sizeof(T));
    return capacity < count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL default_cook_fn(ages_plugin_ctx* ctx, ages_destruct_cook_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    epic::default_cook(ctx->host->space->meters_per_unit, out);
    return AGES_OK;
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t id, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (find_asset(*ctx, id)) return AGES_ERR_STATE;
    const Host host(ctx->host);
    AssetData* data = host.create<AssetData>();
    if (!data) return AGES_ERR_OUT_OF_MEMORY;
    ages_result r = load_asset(host, blob, blob_size, data);
    if (r == AGES_OK && !ctx->assets.push(AssetEntry{id, data})) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) host.destroy(data);
    return r;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i].id != id) continue;
        if (ctx->assets[i].data->users) return AGES_ERR_STATE;
        Host(ctx->host).destroy(ctx->assets[i].data);
        ctx->assets.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, uint64_t id, ages_destruct_asset_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const AssetData* a = find_asset(*ctx, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    fill_asset_info(*a, out);
    return AGES_OK;
}

ages_result AGES_CALL asset_nodes(ages_plugin_ctx* ctx, uint64_t id, ages_destruct_node* out, uint32_t capacity, uint32_t* count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const AssetData* a = find_asset(*ctx, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    return copy_list(a->view.nodes, a->view.node_count, out, capacity, count);
}

ages_result AGES_CALL asset_edges(ages_plugin_ctx* ctx, uint64_t id, ages_destruct_edge* out, uint32_t capacity, uint32_t* count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const AssetData* a = find_asset(*ctx, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    return copy_list(a->view.edges, a->view.edge_count, out, capacity, count);
}

ages_result AGES_CALL asset_hull(ages_plugin_ctx* ctx, uint64_t id, uint32_t node, ages_vec3* out, uint32_t capacity,
                                 uint32_t* count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const AssetData* a = find_asset(*ctx, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    if (node >= a->view.node_count) return AGES_ERR_INVALID_ARG;
    const ages_destruct_node& n = a->view.nodes[node];
    return copy_list(a->view.hull_points + n.hull_first_point, n.hull_point_count, out, capacity, count);
}

ages_result AGES_CALL asset_hull_part_fn(ages_plugin_ctx* ctx, uint64_t id, uint32_t node, uint32_t part, ages_vec3* out,
                                         uint32_t capacity, uint32_t* count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const AssetData* a = find_asset(*ctx, id);
    if (!a) return AGES_ERR_NOT_FOUND;
    if (node >= a->view.node_count) return AGES_ERR_INVALID_ARG;
    const ages_destruct_node& n = a->view.nodes[node];
    if (n.hull_part_count < 2) {
        if (part != 0) return AGES_ERR_INVALID_ARG;
        return copy_list(a->view.hull_points + n.hull_first_point, n.hull_point_count, out, capacity, count);
    }
    if (part >= n.hull_part_count) return AGES_ERR_INVALID_ARG;
    const uint32_t* sizes = a->part_counts + a->part_first[node];
    uint32_t first = n.hull_first_point;
    for (uint32_t k = 0; k < part; ++k) first += sizes[k];
    return copy_list(a->view.hull_points + first, sizes[part], out, capacity, count);
}

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_destruct_world_desc* desc, ages_destruct_world* out)
{
    if (!ctx || !out || !versioned(desc, AGES_DESTRUCT_WORLD_DESC_VERSION)) return AGES_ERR_INVALID_ARG;
    if (desc->flags || !(desc->min_impulse >= 0.0f) ||
        !(desc->breaking_momentum_keep >= 0.0f && desc->breaking_momentum_keep <= 1.0f))
        return AGES_ERR_INVALID_ARG;
    const uint64_t id = ctx->world_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_DESTRUCT_ERR_TOO_MANY;
    const Host host(ctx->host);
    World* w = host.create<World>(host, *desc);
    if (!w) {
        ctx->world_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->worlds[HandlePool::index(id)] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_destruct_world world)
{
    AGES_WORLD(w);
    ctx->worlds[HandlePool::index(world.id)] = nullptr;
    ctx->world_ids.free(world.id);
    Host(ctx->host).destroy(w);
    return AGES_OK;
}

ages_result AGES_CALL object_create_fn(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_object_desc* desc,
                                       ages_destruct_object* out)
{
    AGES_WORLD(w);
    if (!out || !versioned(desc, AGES_DESTRUCT_OBJECT_DESC_VERSION)) return AGES_ERR_INVALID_ARG;
    AssetData* a = find_asset(*ctx, desc->asset_id);
    if (!a) return AGES_ERR_NOT_FOUND;
    return object_create(*w, *a, *desc, out);
}

ages_result AGES_CALL object_destroy_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object)
{
    AGES_WORLD(w);
    return object_destroy(*w, object);
}

ages_result AGES_CALL object_info_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                     ages_destruct_object_info* out)
{
    AGES_WORLD(w);
    return out ? object_info(*w, object, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL body_info_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_body body,
                                   ages_destruct_body_info* out)
{
    AGES_WORLD(w);
    return out ? body_info(*w, body, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL body_shapes_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_body body,
                                     ages_destruct_body_shape* out, uint32_t capacity, uint32_t* count)
{
    AGES_WORLD(w);
    return count && (out || !capacity) ? body_shapes(*w, body, out, capacity, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL bodies_set_state(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_body_state* states,
                                       uint32_t count)
{
    AGES_WORLD(w);
    return states || !count ? set_body_states(*w, states, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL contacts_add(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_contact* contacts,
                                   uint32_t count)
{
    AGES_WORLD(w);
    return contacts || !count ? add_contacts(*w, contacts, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL strain_apply(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_strain* strains,
                                   uint32_t count)
{
    AGES_WORLD(w);
    return strains || !count ? apply_strain(*w, strains, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL fields_apply(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_field_cmd* cmds,
                                   uint32_t count)
{
    AGES_WORLD(w);
    if (!cmds && count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        if (!versioned(&cmds[i], AGES_DESTRUCT_FIELD_CMD_VERSION)) return AGES_ERR_INVALID_ARG;
        const ages_result r = apply_field(*w, cmds[i]);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

ages_result AGES_CALL step_fn(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_step_desc* desc)
{
    AGES_WORLD(w);
    return versioned(desc, AGES_DESTRUCT_STEP_DESC_VERSION) ? step(*w, desc->dt) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL ops_drain(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_op* out, uint32_t capacity,
                                uint32_t* count, uint32_t* remaining)
{
    AGES_WORLD(w);
    return count && remaining && (out || !capacity) ? drain_ops(*w, out, capacity, count, remaining) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_event* out, uint32_t capacity,
                                   uint32_t* count, uint32_t* remaining)
{
    AGES_WORLD(w);
    return count && remaining && (out || !capacity) ? drain_events(*w, out, capacity, count, remaining) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL pieces_write_range(ages_plugin_ctx* ctx, const ages_destruct_pieces_batch* batch, uint32_t begin,
                                         uint32_t end)
{
    if (!batch) return AGES_ERR_INVALID_ARG;
    const World* w = world_of(ctx, batch->world);
    return w ? pieces_write(*w, *batch, begin, end) : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL field_sample_range(ages_plugin_ctx* ctx, const ages_destruct_field_batch* batch, uint32_t begin,
                                         uint32_t end)
{
    return ctx && batch ? field_sample(*batch, begin, end) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL cache_record_begin(ages_plugin_ctx*, ages_destruct_world, const ages_destruct_record_desc*,
                                         ages_destruct_recording*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result AGES_CALL cache_record_end(ages_plugin_ctx*, ages_destruct_recording, const ages_writer*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result AGES_CALL cache_register(ages_plugin_ctx*, uint64_t, const void*, uint64_t) { return AGES_ERR_UNSUPPORTED; }
ages_result AGES_CALL cache_unregister(ages_plugin_ctx*, uint64_t) { return AGES_ERR_UNSUPPORTED; }
ages_result AGES_CALL cache_play(ages_plugin_ctx*, ages_destruct_world, const ages_destruct_play_desc*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result AGES_CALL cache_stop(ages_plugin_ctx*, ages_destruct_world, ages_destruct_object) { return AGES_ERR_UNSUPPORTED; }

ages_result AGES_CALL debug_snapshot(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                     ages_destruct_debug_edge* out, uint32_t capacity, uint32_t* count)
{
    AGES_WORLD(w);
    return count && (out || !capacity) ? debug_edges(*w, object, out, capacity, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL object_release_fn(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_release_desc* desc)
{
    AGES_WORLD(w);
    return versioned(desc, AGES_DESTRUCT_RELEASE_DESC_VERSION) ? release_nodes(*w, *desc) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL object_node_bits_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object, int32_t kind,
                                          uint32_t* out, uint32_t capacity, uint32_t* count)
{
    AGES_WORLD(w);
    return count && (out || !capacity) ? node_bits(*w, object, kind, out, capacity, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL world_set_budget_fn(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_budget_desc* desc)
{
    AGES_WORLD(w);
    if (!desc) {
        w->budget = ages_destruct_budget_desc{};
        return AGES_OK;
    }
    if (!versioned(desc, AGES_DESTRUCT_BUDGET_DESC_VERSION) || (desc->flags & ~AGES_DESTRUCT_BUDGET_FREEZE_OVER_CAP) ||
        !(desc->freeze_after_sleep >= 0.0f) || !(desc->min_volume >= 0.0f) || !(desc->removal_duration >= 0.0f) ||
        !__builtin_isfinite(desc->freeze_after_sleep) || !__builtin_isfinite(desc->min_volume) ||
        !__builtin_isfinite(desc->removal_duration))
        return AGES_ERR_INVALID_ARG;
    w->budget = *desc;
    w->budget._pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL world_stats_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_world_stats* out)
{
    AGES_WORLD(w);
    return out ? world_stats(*w, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL object_node_damage_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                            float* out, uint32_t capacity, uint32_t* count)
{
    AGES_WORLD(w);
    return count && (out || !capacity) ? node_damage(*w, object, out, capacity, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL object_poses_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                      ages_destruct_pose* out, uint32_t capacity, uint32_t* count)
{
    AGES_WORLD(w);
    return count && (out || !capacity) ? object_poses(*w, object, out, capacity, count) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL object_set_poses_fn(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                          const ages_destruct_pose* poses, uint32_t count, uint32_t* applied)
{
    AGES_WORLD(w);
    return poses || !count ? set_poses(*w, object, poses, count, applied) : AGES_ERR_INVALID_ARG;
}

const ages_destruct_api kApi = {
    sizeof(ages_destruct_api),
    AGES_DESTRUCT_API_MINOR,
    builder_create,
    builder_destroy,
    builder_fracture,
    builder_sites,
    builder_cluster,
    builder_edit,
    builder_nodes,
    builder_render_mesh,
    builder_cook,
    default_cook_fn,
    asset_register,
    asset_unregister,
    asset_info,
    asset_nodes,
    asset_edges,
    asset_hull,
    world_create,
    world_destroy,
    object_create_fn,
    object_destroy_fn,
    object_info_fn,
    body_info_fn,
    body_shapes_fn,
    bodies_set_state,
    contacts_add,
    strain_apply,
    fields_apply,
    step_fn,
    ops_drain,
    events_drain,
    pieces_write_range,
    field_sample_range,
    cache_record_begin,
    cache_record_end,
    cache_register,
    cache_unregister,
    cache_play,
    cache_stop,
    debug_snapshot,
    object_release_fn,
    object_node_bits_fn,
    world_set_budget_fn,
    world_stats_fn,
    asset_hull_part_fn,
    object_node_damage_fn,
    object_poses_fn,
    object_set_poses_fn,
};

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host(ctx->host);
    builder_context_shutdown(ctx);
    for (World* w : ctx->worlds) host.destroy(w);   // before the assets they use
    for (const AssetEntry& e : ctx->assets) host.destroy(e.data);
    host.destroy(ctx);
}

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(host);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result r = builder_context_init(ctx);
    if (r != AGES_OK) {
        Host(host).destroy(ctx);
        return r;
    }
    *out = ctx;
    return AGES_OK;
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    return ctx && out ? save_state(*ctx, out) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    return ctx && blob ? load_state(*ctx, blob, blob_size) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL query_key(ages_plugin_ctx*, const char* key, int64_t* out)
{
    if (!key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_worlds")) *out = AGES_DESTRUCT_MAX_WORLDS;
    else if (!strcmp(key, "max_objects")) *out = AGES_DESTRUCT_MAX_OBJECTS;
    else if (!strcmp(key, "max_nodes")) *out = AGES_DESTRUCT_MAX_NODES;
    else if (!strcmp(key, "max_builders")) *out = AGES_DESTRUCT_MAX_BUILDERS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

// Add AGES_CAP_DETERMINISTIC once the two builds have been compared.
const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "destruct", AGES_BUILD_ID, AGES_DESTRUCT_API_MAJOR, AGES_DESTRUCT_API_MINOR,
    AGES_DESTRUCT_STATE_SCHEMA, 1u,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace

} // namespace ages::destruct

AGES_PLUGIN_ENTRY(destruct) { return host_abi_major == AGES_ABI_MAJOR ? &ages::destruct::kDesc : nullptr; }
