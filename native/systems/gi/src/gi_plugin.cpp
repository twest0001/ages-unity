// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "gi" plugin: descriptor, function table, handles and scene objects.
#include "gi_internal.hpp"

namespace ages {
namespace gi {
namespace {

// A new id from `pool` with a zeroed record behind it, or 0.
template <class T>
uint64_t add_record(HandlePool& pool, Array<T>& data)
{
    const uint64_t id = pool.alloc();
    if (id == AGES_NULL_ID) return AGES_NULL_ID;
    const uint32_t index = HandlePool::index(id);
    if (index >= data.size() && !data.resize(index + 1)) {
        pool.free(id);
        return AGES_NULL_ID;
    }
    memset(static_cast<void*>(&data[index]), 0, sizeof(T));
    return id;
}

bool accept_transform(const ages_transform& in, ages_transform* out)
{
    const ages_quat q = in.rot;
    if (!finite(q.x) || !finite(q.y) || !finite(q.z) || !finite(q.w) || !finite(in.pos) || !finite(in.scale))
        return false;
    memset(out, 0, sizeof(*out));
    out->rot = dmath::quat_normalize(q);
    out->pos = in.pos;
    out->scale = in.scale;
    return true;
}

ages_result AGES_CALL default_settings(ages_plugin_ctx* ctx, ages_gi_settings* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_GI_SETTINGS_VERSION) return AGES_ERR_VERSION;
    default_settings_for(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL scene_create(ages_plugin_ctx* ctx, ages_gi_scene* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = add_record(ctx->scenes, ctx->scene_data);
    return out->id == AGES_NULL_ID ? AGES_ERR_OUT_OF_MEMORY : AGES_OK;
}

void drop_instance(ages_plugin_ctx* ctx, uint64_t id)
{
    const Instance& in = ctx->instance_data[HandlePool::index(id)];
    --ctx->mesh_data[HandlePool::index(in.mesh)].users;
    --ctx->scene_data[HandlePool::index(in.scene)].instance_count;
    ctx->instances.free(id);
}

void drop_view(ages_plugin_ctx* ctx, uint64_t id)
{
    View*& v = ctx->view_data[HandlePool::index(id)];
    --ctx->scene_data[HandlePool::index(v->scene)].view_count;
    ctx->host.destroy(v);
    v = nullptr;
    ctx->views.free(id);
}

ages_result AGES_CALL scene_destroy(ages_plugin_ctx* ctx, ages_gi_scene scene)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->scenes.valid(scene.id)) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = ctx->views.size(); i > 0; --i)
        if (ctx->view_data[ctx->views.index_at(i - 1)]->scene == scene.id) drop_view(ctx, ctx->views.id_at(i - 1));
    for (uint32_t i = ctx->instances.size(); i > 0; --i)
        if (ctx->instance_data[ctx->instances.index_at(i - 1)].scene == scene.id)
            drop_instance(ctx, ctx->instances.id_at(i - 1));
    ctx->scenes.free(scene.id);
    return AGES_OK;
}

ages_result AGES_CALL mesh_register(ages_plugin_ctx* ctx, const ages_cview* cards, ages_gi_mesh* out)
{
    if (!ctx || !cards || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (cards->count > AGES_GI_MAX_CARDS_PER_MESH ||
        (cards->count && (!cards->data || cards->stride < sizeof(ages_gi_card))))
        return AGES_ERR_INVALID_ARG;
    Mesh mesh = {};
    mesh.card_count = uint32_t(cards->count);
    for (uint32_t i = 0; i < mesh.card_count; ++i) {
        ages_gi_card& c = mesh.cards[i];
        memcpy(&c, static_cast<const uint8_t*>(cards->data) + uint64_t(i) * cards->stride, sizeof(c));
        if (!card_ok(c)) return AGES_ERR_INVALID_ARG;
    }
    const uint64_t id = add_record(ctx->meshes, ctx->mesh_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    ctx->mesh_data[HandlePool::index(id)] = mesh;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL mesh_release(ages_plugin_ctx* ctx, ages_gi_mesh mesh)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->meshes.valid(mesh.id)) return AGES_ERR_INVALID_HANDLE;
    if (ctx->mesh_data[HandlePool::index(mesh.id)].users) return AGES_ERR_STATE;
    ctx->meshes.free(mesh.id);
    return AGES_OK;
}

ages_result AGES_CALL instances_create(ages_plugin_ctx* ctx, ages_gi_scene scene, const ages_gi_instance_desc* descs,
                                       uint32_t count, ages_gi_instance* out)
{
    if (!ctx || (count && (!descs || !out)) || count > kMaxInstances) return AGES_ERR_INVALID_ARG;
    if (!ctx->scenes.valid(scene.id)) return AGES_ERR_INVALID_HANDLE;
    if (ctx->instances.size() + count > kMaxInstances) return AGES_ERR_STATE;
    ages_transform t;
    for (uint32_t i = 0; i < count; ++i) {
        if (!ctx->meshes.valid(descs[i].mesh.id)) return AGES_ERR_INVALID_HANDLE;
        if (!accept_transform(descs[i].transform, &t)) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t id = add_record(ctx->instances, ctx->instance_data);
        if (id == AGES_NULL_ID) {
            for (uint32_t j = i; j > 0; --j) drop_instance(ctx, out[j - 1].id);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        Instance& in = ctx->instance_data[HandlePool::index(id)];
        in.scene = scene.id;
        in.mesh = descs[i].mesh.id;
        accept_transform(descs[i].transform, &in.transform);
        in.flags = descs[i].flags & AGES_GI_INSTANCE_TWO_SIDED;
        in.capture_revision = in.light_revision = 1;
        ++ctx->mesh_data[HandlePool::index(in.mesh)].users;
        ++ctx->scene_data[HandlePool::index(scene.id)].instance_count;
        out[i].id = id;
    }
    return AGES_OK;
}

ages_result AGES_CALL instances_destroy(ages_plugin_ctx* ctx, const ages_gi_instance* instances, uint32_t count)
{
    if (!ctx || (count && !instances)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!ctx->instances.valid(instances[i].id)) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i)
        if (ctx->instances.valid(instances[i].id)) drop_instance(ctx, instances[i].id);  // duplicates
    return AGES_OK;
}

ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, const ages_gi_instance_update* updates, uint32_t count)
{
    if (!ctx || (count && !updates)) return AGES_ERR_INVALID_ARG;
    ages_transform t;
    for (uint32_t i = 0; i < count; ++i) {
        if (!ctx->instances.valid(updates[i].instance.id)) return AGES_ERR_INVALID_HANDLE;
        if (!accept_transform(updates[i].transform, &t)) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < count; ++i) {
        Instance& in = ctx->instance_data[HandlePool::index(updates[i].instance.id)];
        accept_transform(updates[i].transform, &t);
        if (memcmp(&t, &in.transform, sizeof(t)) == 0) continue;
        if (memcmp(&t.rot, &in.transform.rot, sizeof(t.rot)) != 0 ||
            memcmp(&t.scale, &in.transform.scale, sizeof(t.scale)) != 0)
            ++in.capture_revision;
        ++in.light_revision;
        in.transform = t;
    }
    return AGES_OK;
}

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, ages_gi_scene scene, const ages_gi_settings* settings,
                                  ages_gi_view* out)
{
    if (!ctx || !settings || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!ctx->scenes.valid(scene.id)) return AGES_ERR_INVALID_HANDLE;
    if (ctx->views.size() >= kMaxViews) return AGES_ERR_STATE;
    ages_gi_settings accepted;
    ages_result r = accept_settings(settings, &accepted);
    if (r != AGES_OK) return r;
    View* view = nullptr;
    r = create_view(ctx, scene.id, accepted, &view);
    if (r != AGES_OK) return r;
    const uint64_t id = add_record(ctx->views, ctx->view_data);
    if (id == AGES_NULL_ID) {
        ctx->host.destroy(view);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->view_data[HandlePool::index(id)] = view;
    ++ctx->scene_data[HandlePool::index(scene.id)].view_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_gi_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->views.valid(view.id)) return AGES_ERR_INVALID_HANDLE;
    drop_view(ctx, view.id);
    return AGES_OK;
}

// ---- plugin -------------------------------------------------------------------------

const ages_gi_api kApi = {
    sizeof(ages_gi_api), AGES_GI_API_MINOR,
    default_settings, cards_build,
    scene_create, scene_destroy,
    mesh_register, mesh_release,
    instances_create, instances_destroy, instances_update,
    view_create, view_destroy, view_set_settings,
    view_update, view_write, view_stats, view_get_settings,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const float mpu = host->space->meters_per_unit;
    if (!(mpu > 0.0f) || !finite(mpu)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_scenes")) *out = kMaxScenes;
    else if (!strcmp(key, "max_views")) *out = kMaxViews;
    else if (!strcmp(key, "max_cards")) *out = AGES_GI_MAX_CARDS;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_gi_gpu_card);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "gi", AGES_BUILD_ID, AGES_GI_API_MAJOR, AGES_GI_API_MINOR,
    AGES_GI_STATE_SCHEMA, AGES_GI_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

bool card_ok(const ages_gi_card& c)
{
    return finite(c.center) && finite(c.extent) && finite(c.coverage) && c.direction < AGES_GI_DIR_COUNT &&
           c.extent.x >= 0.0f && c.extent.y >= 0.0f && c.extent.z >= 0.0f;
}

}  // namespace gi
}  // namespace ages

AGES_PLUGIN_ENTRY(gi) { return host_abi_major == AGES_ABI_MAJOR ? &ages::gi::kDesc : nullptr; }
