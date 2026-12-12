// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mesh and spatial handles.

#include "ops_internal.hpp"

namespace ages {
namespace geom {

MeshObject* find_mesh(const ages_plugin_ctx* ctx, ages_geom_mesh mesh)
{
    if (!ctx || !ctx->mesh_ids.valid(mesh.id)) return nullptr;
    return ctx->meshes[ages::HandlePool::index(mesh.id)];
}

SpatialObject* find_spatial(const ages_plugin_ctx* ctx, ages_geom_spatial spatial)
{
    if (!ctx || !ctx->spatial_ids.valid(spatial.id)) return nullptr;
    return ctx->spatials[ages::HandlePool::index(spatial.id)];
}

void clear_objects(ages_plugin_ctx* ctx)
{
    for (SpatialObject* s : ctx->spatials) destroy_spatial_object(ctx->host, s);
    for (MeshObject* m : ctx->meshes) ctx->host.destroy(m);
    ctx->spatials.Empty();
    ctx->meshes.Empty();
    ctx->spatial_ids.clear();
    ctx->mesh_ids.clear();
}

void touch(ages_plugin_ctx* ctx, MeshObject& mesh)
{
    mesh.Stamp = __atomic_fetch_add(&ctx->next_stamp, 1, __ATOMIC_RELAXED);
}

namespace {

// Stores object at the new id's slot. False if the pool is full.
template <class T>
bool bind_slot(ages::HandlePool& ids, TArray<T*>& slots, T* object, uint64_t* out_id)
{
    const uint64_t id = ids.alloc();
    if (id == AGES_NULL_ID) return false;
    const int32 index = (int32)ages::HandlePool::index(id);
    if (index >= slots.Num()) slots.SetNumZeroed(index + 1);
    slots[index] = object;
    *out_id = id;
    return true;
}

}  // namespace

namespace api {

ages_result AGES_CALL mesh_create(ages_plugin_ctx* ctx, uint64_t user, ages_geom_mesh* out_mesh)
{
    if (!ctx || !out_mesh) return AGES_ERR_INVALID_ARG;
    out_mesh->id = AGES_NULL_ID;
    MeshObject* object = ctx->host.create<MeshObject>();
    if (!object) return AGES_ERR_OUT_OF_MEMORY;
    object->User = user;
    if (!bind_slot(ctx->mesh_ids, ctx->meshes, object, &out_mesh->id)) {
        ctx->host.destroy(object);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    touch(ctx, *object);
    return AGES_OK;
}

ages_result AGES_CALL mesh_destroy(ages_plugin_ctx* ctx, ages_geom_mesh mesh)
{
    MeshObject* object = find_mesh(ctx, mesh);
    if (!object) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (object->SpatialRefs > 0) return AGES_ERR_STATE;
    ctx->meshes[ages::HandlePool::index(mesh.id)] = nullptr;
    ctx->mesh_ids.free(mesh.id);
    ctx->host.destroy(object);
    return AGES_OK;
}

ages_result AGES_CALL mesh_list(ages_plugin_ctx* ctx, ages_geom_mesh_entry* out_entries, uint32_t capacity,
                                uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out_entries)) return AGES_ERR_INVALID_ARG;
    const uint32_t count = ctx->mesh_ids.size();
    for (uint32_t i = 0; i < count && i < capacity; ++i) {
        out_entries[i].mesh.id = ctx->mesh_ids.id_at(i);
        out_entries[i].user = ctx->meshes[ctx->mesh_ids.index_at(i)]->User;
    }
    *out_count = count;
    return AGES_OK;
}

ages_result AGES_CALL spatial_create(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                     ages_geom_spatial* out_spatial)
{
    if (!ctx || !out_spatial || (flags & ~AGES_GEOM_SPATIAL_WINDING)) return AGES_ERR_INVALID_ARG;
    out_spatial->id = AGES_NULL_ID;
    MeshObject* object = find_mesh(ctx, mesh);
    if (!object) return AGES_ERR_INVALID_HANDLE;
    SpatialObject* spatial = create_spatial_object(ctx->host, mesh, flags);
    if (!spatial) return AGES_ERR_OUT_OF_MEMORY;
    if (!bind_slot(ctx->spatial_ids, ctx->spatials, spatial, &out_spatial->id)) {
        destroy_spatial_object(ctx->host, spatial);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ++object->SpatialRefs;
    return AGES_OK;
}

ages_result AGES_CALL spatial_destroy(ages_plugin_ctx* ctx, ages_geom_spatial spatial)
{
    SpatialObject* object = find_spatial(ctx, spatial);
    if (!object) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (MeshObject* mesh = find_mesh(ctx, spatial_object_mesh(object))) --mesh->SpatialRefs;
    ctx->spatials[ages::HandlePool::index(spatial.id)] = nullptr;
    ctx->spatial_ids.free(spatial.id);
    destroy_spatial_object(ctx->host, object);
    return AGES_OK;
}

}  // namespace api

}  // namespace geom
}  // namespace ages
