// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// READ entry points: instance info, particle readback, debug lines and stats.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

// Solver space (internal cm) -> world, host units.
ages_vec3 world_out(const Units& u, const Instance& sim, const Vec3& p)
{
    return u.vec_out(p * solver_scale(sim.component_to_world) + sim.local_space_location);
}

}  // namespace

ages_result AGES_CALL api_instance_info(ages_plugin_ctx* ctx, ages_cloth_instance instance, ages_cloth_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const Instance& sim = rec->sim;
    const uint32_t size = out->size;
    memset(out, 0, sizeof *out);
    out->size = size;
    out->version = AGES_CLOTH_DESC_VERSION;
    out->asset_id = rec->asset_id;
    out->user = rec->user;
    out->lod = rec->lod;
    out->particle_count = uint32_t(sim.particle_count());
    out->kinematic_count = uint32_t(sim.kinematic_count);
    out->collider_count = rec->colliders.size();
    out->flags = (sim.state_flags & ~AGES_CLOTH_STATE_ENABLED) | (rec->enabled ? AGES_CLOTH_STATE_ENABLED : 0);
    out->iterations_used = uint32_t(sim.iterations_used);
    out->substeps_used = uint32_t(sim.substeps_used);
    out->bone_count = rec->bone_count;
    if (sim.has_state) {
        out->bounds_min = world_out(ctx->units, sim, sim.bounds.min);
        out->bounds_max = world_out(ctx->units, sim, sim.bounds.max);
    }
    out->time = sim.time;
    return AGES_OK;
}

ages_result AGES_CALL api_instance_read_particles(ages_plugin_ctx* ctx, ages_cloth_instance instance, int32_t space,
                                                  const ages_view* positions, const ages_view* normals,
                                                  uint32_t* out_count)
{
    if (!ctx || !out_count || !positions || (space != AGES_CLOTH_SPACE_COMPONENT && space != AGES_CLOTH_SPACE_WORLD))
        return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const Instance& sim = rec->sim;
    const uint32_t count = uint32_t(sim.particle_count());
    *out_count = count;
    if (positions->count < count || (normals && normals->data && normals->count < count)) return AGES_ERR_BUFFER_TOO_SMALL;
    if (!positions->data || positions->stride < sizeof(ages_vec3)
        || (normals && normals->data && normals->stride < sizeof(ages_vec3)))
        return AGES_ERR_INVALID_ARG;
    const Units& u = ctx->units;
    RigidTransform3 component = sim.component_to_world;
    for (uint32_t i = 0; i < count; ++i) {
        Vec3 p = sim.x[i] * solver_scale(component) + sim.local_space_location;
        Vec3 n = sim.normals[i];
        if (space == AGES_CLOTH_SPACE_COMPONENT) {
            p = component.inverse_transform_position(p);
            n = component.inverse_transform_vector_no_scale(n);
        }
        const ages_vec3 ap = u.vec_out(p);
        memcpy(static_cast<uint8_t*>(positions->data) + size_t(i) * positions->stride, &ap, sizeof ap);
        if (normals && normals->data) {
            const ages_vec3 an = Units::dir_out(n);
            memcpy(static_cast<uint8_t*>(normals->data) + size_t(i) * normals->stride, &an, sizeof an);
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL api_stats(ages_plugin_ctx* ctx, ages_cloth_stats* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const uint32_t size = out->size;
    memset(out, 0, sizeof *out);
    out->size = size;
    out->version = AGES_CLOTH_DESC_VERSION;
    out->asset_bytes = ctx->asset_bytes;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const InstanceRecord& rec = *ctx->instances[ctx->pool.index_at(i)];
        ++out->instances;
        if (rec.enabled) {
            ++out->enabled_instances;
            out->particles += uint64_t(rec.sim.particle_count());
        }
        out->state_bytes += instance_state_bytes(rec.sim) + rec.runtime.bytes() + sizeof(InstanceRecord);
    }
    return AGES_OK;
}

ages_result deform_source(ages_plugin_ctx* ctx, ages_cloth_instance instance, DeformSource* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    const AssetEntry* asset = ctx->find_asset(rec->asset_id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    const Instance& sim = rec->sim;
    out->asset = &asset->asset;
    out->asset_id = rec->asset_id;
    out->lod = int32_t(rec->lod);
    out->particle_count = sim.particle_count();
    out->sim_positions = sim.x.data();
    out->sim_normals = sim.normals.data();
    out->bone_map = rec->bone_map.data();
    out->bone_count = rec->bone_count;
    out->has_state = sim.has_state;
    out->component_to_world = sim.component_to_world;
    // solver -> world is the component scale, then the local space location.
    RigidTransform3 solver_to_world = RigidTransform3::identity();
    solver_to_world.translation = sim.local_space_location;
    solver_to_world.scale = Vec3(solver_scale(sim.component_to_world));
    out->solver_to_component = solver_to_world * sim.component_to_world.inverse();
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
