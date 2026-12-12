// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "hair" plugin: descriptor, function table, asset registry and instances.
// The per-frame work is in hair_frame.cpp, the state blob in hair_state.cpp.
#include "src/hair_internal.hpp"

ages::hair::Asset* ages_plugin_ctx::asset(ages_asset_id id, uint32_t kind)
{
    for (uint32_t i = 0u; i < assets.size(); ++i) {
        if (assets[i].id == id) return assets[i].kind == kind ? &assets[i] : nullptr;
    }
    return nullptr;
}

ages::hair::Instance* ages_plugin_ctx::instance(ages_hair_instance h)
{
    if (!handles.valid(h.id)) return nullptr;
    const uint32_t index = ages::HandlePool::index(h.id);
    return index < instances.size() ? instances[index] : nullptr;
}

namespace ages {
namespace hair {

void destroy_instances(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0u; i < ctx->instances.size(); ++i) {
        ctx->host.destroy(ctx->instances[i]);
        ctx->instances[i] = nullptr;
    }
    ctx->instances.clear();
    ctx->handles.clear();
    for (uint32_t i = 0u; i < ctx->assets.size(); ++i) ctx->assets[i].users = 0u;
}

namespace {

template <class T>
bool block_ok(const T* out)
{
    return out && out->size >= sizeof(T) && out->version == AGES_HAIR_STRUCT_VERSION;
}

// ---- defaults and cooking --------------------------------------------------------

ages_result AGES_CALL default_params(ages_plugin_ctx* ctx, ages_hair_params* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_HAIR_PARAMS_VERSION) return AGES_ERR_VERSION;
    ages_hair_epic_default_params(&ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_cook_settings(ages_plugin_ctx* ctx, ages_hair_cook_settings* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_HAIR_COOK_VERSION) return AGES_ERR_VERSION;
    hair_cook_default_settings(out);
    return AGES_OK;
}

ages_result AGES_CALL groom_cook(ages_plugin_ctx* ctx, const ages_hair_groom_desc* desc,
                                 const ages_hair_cook_settings* settings, const ages_writer* out)
{
    if (!ctx || !desc || !settings || !out || !out->write || desc->size < sizeof(*desc) ||
        settings->size < sizeof(*settings)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (desc->version != AGES_HAIR_COOK_VERSION || settings->version != AGES_HAIR_COOK_VERSION) return AGES_ERR_VERSION;
    return hair_cook_groom(ctx->host.api(), desc, settings, out);
}

ages_result AGES_CALL binding_cook(ages_plugin_ctx* ctx, ages_asset_id groom, const ages_hair_mesh_desc* mesh,
                                   const ages_hair_binding_settings* settings, const ages_writer* out)
{
    if (!ctx || !mesh || !settings || !out || !out->write || mesh->size < sizeof(*mesh) ||
        settings->size < sizeof(*settings)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (mesh->version != AGES_HAIR_COOK_VERSION || settings->version != AGES_HAIR_COOK_VERSION) return AGES_ERR_VERSION;
    const Asset* a = ctx->asset(groom, AGES_ASSET_HAIR_GROOM);
    if (!a) return AGES_ERR_NOT_FOUND;
    return hair_cook_binding(ctx->host.api(), &a->groom, mesh, settings, out);
}

// ---- assets ------------------------------------------------------------------------

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t blob_size)
{
    if (!ctx || !id || !blob || blob_size < sizeof(ages_asset_header)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0u; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i].id == id) return AGES_ERR_STATE;
    }
    if (ctx->assets.size() >= AGES_HAIR_MAX_ASSETS) return AGES_ERR_STATE;

    Asset a = {};
    a.id = id;
    a.size = blob_size;
    a.memory = ctx->host.alloc_bytes(blob_size, 16u, AGES_MEM_ASSET);
    if (!a.memory) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(a.memory, blob, blob_size);
    memcpy(&a.kind, a.memory, sizeof(a.kind));

    ages_result r = AGES_ERR_CORRUPT_DATA;
    if (a.kind == AGES_ASSET_HAIR_GROOM) r = hair_groom_open(a.memory, blob_size, &a.groom);
    else if (a.kind == AGES_ASSET_HAIR_BINDING) r = hair_binding_open(a.memory, blob_size, &a.binding);
    if (r == AGES_OK && !ctx->assets.push(a)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) ctx->host.free(a.memory);
    return r;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0u; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i].id != id) continue;
        if (ctx->assets[i].users) return AGES_ERR_STATE;
        ctx->host.free(ctx->assets[i].memory);
        ctx->assets[i] = ctx->assets[ctx->assets.size() - 1u];
        ctx->assets.resize(ctx->assets.size() - 1u);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL groom_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_hair_groom_info* out)
{
    if (!ctx || !block_ok(out)) return AGES_ERR_INVALID_ARG;
    const Asset* a = ctx->asset(id, AGES_ASSET_HAIR_GROOM);
    if (!a) return AGES_ERR_NOT_FOUND;
    const ages_hair_groom_header& h = *a->groom.header;
    out->curve_count = h.curve_count;
    out->point_count = h.point_count;
    out->guide_count = h.guide_count;
    out->guide_point_count = h.guide_point_count;
    out->points_per_guide = h.points_per_guide;
    out->max_points_per_curve = h.max_points_per_curve;
    memcpy(out->bounds_min, h.bounds_min, sizeof(out->bounds_min));
    memcpy(out->bounds_max, h.bounds_max, sizeof(out->bounds_max));
    out->max_radius = h.max_radius;
    out->max_strand_length = h.max_strand_length;
    out->content_hash = a->groom.content_hash;
    return AGES_OK;
}

ages_result AGES_CALL binding_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_hair_binding_info* out)
{
    if (!ctx || !block_ok(out)) return AGES_ERR_INVALID_ARG;
    const Asset* a = ctx->asset(id, AGES_ASSET_HAIR_BINDING);
    if (!a) return AGES_ERR_NOT_FOUND;
    const ages_hair_binding_header& h = *a->binding.header;
    out->curve_count = h.curve_count;
    out->guide_count = h.guide_count;
    out->unique_vertex_count = h.unique_vertex_count;
    out->unique_triangle_count = h.unique_triangle_count;
    out->mesh_vertex_count = h.mesh_vertex_count;
    out->mesh_index_count = h.mesh_index_count;
    out->groom_hash = h.groom_hash;
    out->mesh_hash = h.mesh_hash;
    out->content_hash = a->binding.content_hash;
    return AGES_OK;
}

// ---- instances ----------------------------------------------------------------------

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_hair_instance_desc* desc,
                                      ages_hair_instance* out_instance)
{
    if (!ctx || !desc || !out_instance) return AGES_ERR_INVALID_ARG;
    out_instance->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_HAIR_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (ctx->frame_open || ctx->handles.size() >= AGES_HAIR_MAX_INSTANCES) return AGES_ERR_STATE;
    if (!ctx->asset(desc->groom, AGES_ASSET_HAIR_GROOM) ||
        (desc->binding && !ctx->asset(desc->binding, AGES_ASSET_HAIR_BINDING))) {
        return AGES_ERR_NOT_FOUND;
    }

    ages_hair_params params;
    ages_hair_epic_default_params(&ctx->host.space(), &params);
    if (desc->params) {
        const ages_result r = accept_params(*desc->params, &params);
        if (r != AGES_OK) return r;
    }

    Instance* in = ctx->host.create<Instance>(ctx->host);
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    in->groom_id = desc->groom;
    in->binding_id = desc->binding;
    in->params = params;
    in->id = ctx->handles.alloc();
    if (in->id == AGES_NULL_ID) {
        ctx->host.destroy(in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t index = HandlePool::index(in->id);
    ages_result r = AGES_OK;
    if (index >= ctx->instances.size() && !ctx->instances.resize(index + 1u)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK) r = ensure_linked(ctx, *in);
    if (r != AGES_OK) {
        ctx->handles.free(in->id);
        ctx->host.destroy(in);
        return r;
    }
    ctx->instances[index] = in;
    out_instance->id = in->id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_hair_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (ctx->frame_open) return AGES_ERR_STATE;
    if (in->linked) {
        Asset* groom = ctx->asset(in->groom_id, AGES_ASSET_HAIR_GROOM);
        if (groom && groom->users) --groom->users;
        Asset* binding = in->binding_id ? ctx->asset(in->binding_id, AGES_ASSET_HAIR_BINDING) : nullptr;
        if (binding && binding->users) --binding->users;
    }
    ctx->instances[HandlePool::index(instance.id)] = nullptr;
    ctx->handles.free(instance.id);
    ctx->host.destroy(in);
    return AGES_OK;
}

ages_result AGES_CALL instance_set_params(ages_plugin_ctx* ctx, ages_hair_instance instance,
                                          const ages_hair_params* params)
{
    if (!ctx || !params) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (ctx->frame_open) return AGES_ERR_STATE;
    const ages_result r = accept_params(*params, &in->params);
    if (r == AGES_OK) rebuild_masses(*in, ctx->host.space().meters_per_unit);
    return r;
}

ages_result AGES_CALL instance_get_params(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_hair_params* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_HAIR_PARAMS_VERSION) return AGES_ERR_VERSION;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    *out = in->params;
    return AGES_OK;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_hair_instance_info* out)
{
    if (!ctx || !block_ok(out)) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    out->curve_count = in->curve_count;
    out->point_count = in->point_count;
    out->guide_count = in->guide_count;
    out->guide_point_count = in->guide_count * in->points;
    out->points_per_guide = in->points;
    out->unique_vertex_count = in->unique_vertices;
    out->steps_last_frame = in->steps_last_frame;
    out->_pad0 = 0u;
    return AGES_OK;
}

ages_result AGES_CALL debug_guides(ages_plugin_ctx* ctx, ages_hair_instance instance, ages_view out,
                                   uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (!in->linked) return AGES_ERR_STATE;
    const uint32_t count = in->guide_count * in->points;
    *out_count = count;
    if (out.count < count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (!out.data || out.stride < sizeof(ages_hair_debug_point)) return AGES_ERR_INVALID_ARG;

    const bool simulated = in->initialised && in->has_last_transform;
    const float to_units =
        simulated ? 1.0f / (ctx->host.space().meters_per_unit * 100.0f * in->last_transform.scale.x) : 1.0f;
    uint8_t* data = static_cast<uint8_t*>(out.data);
    for (uint32_t g = 0u; g < in->guide_count; ++g) {
        for (uint32_t k = 0u; k < in->points; ++k) {
            const uint32_t node = g * in->nodes + k + 1u; // node 0 is virtual
            ages_hair_debug_point p;
            p.position = simulated ? dmath::scale(in->position[node], to_units) : in->rest[node];
            p.guide = g;
            memcpy(data + (uint64_t)(g * in->points + k) * out.stride, &p, sizeof(p));
        }
    }
    return AGES_OK;
}

// ---- plugin -------------------------------------------------------------------------

const ages_hair_api kApi = {
    sizeof(ages_hair_api), AGES_HAIR_API_MINOR,
    default_params, default_cook_settings,
    groom_cook, binding_cook,
    asset_register, asset_unregister, groom_info, binding_info,
    instance_create, instance_destroy, instance_set_params, instance_get_params, instance_info,
    frame_begin, simulate_range, frame_end,
    lod_evaluate, debug_guides,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *host->space;
    if (!(space.meters_per_unit > 0.0f) || !__builtin_isfinite(space.meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    destroy_instances(ctx);
    for (uint32_t i = 0u; i < ctx->assets.size(); ++i) host.free(ctx->assets[i].memory);
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_assets")) *out = AGES_HAIR_MAX_ASSETS;
    else if (!strcmp(key, "max_instances")) *out = AGES_HAIR_MAX_INSTANCES;
    else if (!strcmp(key, "max_curves")) *out = AGES_HAIR_MAX_CURVES;
    else if (!strcmp(key, "max_guides")) *out = AGES_HAIR_MAX_GUIDES;
    else if (!strcmp(key, "max_colliders")) *out = AGES_HAIR_MAX_COLLIDERS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

// AGES_CAP_DETERMINISTIC is added once a cross-platform test proves it.
const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "hair", AGES_BUILD_ID, AGES_HAIR_API_MAJOR, AGES_HAIR_API_MINOR,
    AGES_HAIR_STATE_SCHEMA, AGES_HAIR_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace
} // namespace hair
} // namespace ages

AGES_PLUGIN_ENTRY(hair) { return host_abi_major == AGES_ABI_MAJOR ? &ages::hair::kDesc : nullptr; }
