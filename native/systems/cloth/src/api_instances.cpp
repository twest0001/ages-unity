// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instance lifetime, config, colliders and commands.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint32_t kInstanceFlags = AGES_CLOTH_INSTANCE_DISABLED | AGES_CLOTH_INSTANCE_SERIAL
    | AGES_CLOTH_INSTANCE_RESET_AFTER_TELEPORT | AGES_CLOTH_INSTANCE_WORLD_COLLISION;

ages_result check_colliders(const ages_cloth_collider* colliders, uint32_t count, uint32_t bone_count)
{
    if (count > AGES_CLOTH_MAX_COLLIDERS || (count && !colliders)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = validate_collider(colliders[i], bone_count, false);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

// Copies the colliders with their planes and points. The record is unchanged on failure.
ages_result copy_colliders(ages_plugin_ctx& ctx, InstanceRecord& rec, const ages_cloth_collider* colliders, uint32_t count)
{
    uint64_t planes = 0, points = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (colliders[i].type != AGES_CLOTH_COLLIDER_CONVEX) continue;
        planes += colliders[i].plane_count;
        points += colliders[i].points ? colliders[i].point_count : 0;
    }
    if (planes > (1u << 24) || points > (1u << 24)) return AGES_ERR_INVALID_ARG;
    Array<ages_cloth_collider> new_colliders(ctx.host);
    Array<ages_cloth_vec4> new_planes(ctx.host);
    Array<ages_vec3> new_points(ctx.host);
    if (!new_colliders.append(colliders, count) || !new_planes.resize(uint32_t(planes))
        || !new_points.resize(uint32_t(points)))
        return AGES_ERR_OUT_OF_MEMORY;
    uint32_t plane_at = 0, point_at = 0;
    for (uint32_t i = 0; i < count; ++i) {
        ages_cloth_collider& c = new_colliders[i];
        const ages_cloth_vec4* src_planes = c.planes;
        const ages_vec3* src_points = c.points;
        c.planes = nullptr;
        c.points = nullptr;
        if (c.type != AGES_CLOTH_COLLIDER_CONVEX) {
            c.plane_count = 0;
            c.point_count = 0;
            continue;
        }
        if (c.plane_count) {
            memcpy(new_planes.data() + plane_at, src_planes, size_t(c.plane_count) * sizeof(*src_planes));
            c.planes = new_planes.data() + plane_at;
            plane_at += c.plane_count;
        }
        if (!src_points) c.point_count = 0;
        if (c.point_count) {
            memcpy(new_points.data() + point_at, src_points, size_t(c.point_count) * sizeof(*src_points));
            c.points = new_points.data() + point_at;
            point_at += c.point_count;
        }
    }
    rec.colliders.swap(new_colliders);
    rec.planes.swap(new_planes);
    rec.points.swap(new_points);
    return AGES_OK;
}

}  // namespace

ages_result create_collision(ages_plugin_ctx& ctx, InstanceRecord& rec, const AssetEntry& asset)
{
    const LodView& lod = asset.asset.lods[rec.lod];
    CollisionCreateDesc d = {};
    d.host = ctx.host.api();
    d.units = ctx.units;
    d.colliders = rec.colliders.data();
    d.collider_count = rec.colliders.size();
    d.world_collision = rec.flags & AGES_CLOTH_INSTANCE_WORLD_COLLISION;
    d.config = &rec.config;
    d.lod = &lod;
    d.inv_m = lod.inv_mass.data;
    return collision_create(d, &rec.collision);
}

void update_sim_config(const Units& units, InstanceRecord& rec)
{
    rec.sim_config = rec.config;
    const ages_vec3 v = rec.config.max_linear_velocity, a = rec.config.max_linear_acceleration;
    rec.sim_config.max_linear_velocity = {v.x * units.k, v.y * units.k, v.z * units.k};
    rec.sim_config.max_linear_acceleration = {a.x * units.k, a.y * units.k, a.z * units.k};
}

ages_result setup_sim(const Units& units, InstanceRecord& rec, const AssetEntry& asset)
{
    const AssetView& view = asset.asset;
    update_sim_config(units, rec);
    const ages_result r = instance_init(rec.sim, view.lods[rec.lod], rec.sim_config);
    if (r != AGES_OK) return r;
    rec.sim.asset = &view;
    rec.sim.bone_map = rec.bone_map.data();
    rec.sim.collision = rec.collision;
    if (!rec.sim.skin.resize(uint32_t(view.bone_names.count)) || !rec.bone_scratch.resize(rec.bone_count))
        return AGES_ERR_OUT_OF_MEMORY;
    // Constraints were rebuilt for this LOD: pins keep the particles that still exist, tears are mended.
    if (!runtime_rebind(rec.runtime, rec.sim, false)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

namespace {

// Switches rec to `lod`. Between adjacent LODs with a cooked embedding the particles
// carry over (5.9 WrapDeformLOD); otherwise the next step starts from the animation pose.
ages_result switch_lod(ages_plugin_ctx& ctx, InstanceRecord& rec, const AssetEntry& asset, uint32_t lod)
{
    const uint32_t old_lod = rec.lod;
    Instance& sim = rec.sim;
    const LodView& next = asset.asset.lods[lod];
    const View<const MeshToMeshVertData> mapping = lod + 1 == old_lod ? next.lod_down
        : (old_lod + 1 == lod ? next.lod_up : View<const MeshToMeshVertData>{nullptr, 0});
    const bool carry = sim.has_state && mapping.count == next.particle_count && next.particle_count > 0;

    Array<Vec3> x(ctx.host, AGES_MEM_TEMP), v(ctx.host, AGES_MEM_TEMP), n(ctx.host, AGES_MEM_TEMP),
        anim(ctx.host, AGES_MEM_TEMP), anim_n(ctx.host, AGES_MEM_TEMP);
    if (carry) {
        const uint32_t count = uint32_t(sim.particle_count());
        if (!x.append(sim.x.data(), count) || !v.append(sim.v.data(), count) || !n.append(sim.normals.data(), count)
            || !anim.append(sim.animation_positions.data(), count)
            || !anim_n.append(sim.animation_normals.data(), count))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    rec.lod = lod;
    ages_result r = setup_sim(ctx.units, rec, asset);
    if (r == AGES_OK) r = collision_set_lod(*rec.collision, next, next.inv_mass.data);
    if (r != AGES_OK) {
        rec.lod = old_lod;
        setup_sim(ctx.units, rec, asset);   // best effort: back on the old LOD, starting from the pose
        return r;
    }
    rec.lod_changed = 1;
    if (!carry) return AGES_OK;

    WrapDeformInput in = {};
    in.mapping = mapping;
    in.influence_count = 1;
    in.sim_positions = x.data();
    in.sim_normals = n.data();
    wrap_deform(in, 0, next.particle_count, sim.x.data(), sim.normals.data(), nullptr);
    in.sim_positions = anim.data();
    in.sim_normals = anim_n.data();
    wrap_deform(in, 0, next.particle_count, sim.animation_positions.data(), sim.animation_normals.data(), nullptr);
    for (int32_t i = 0; i < next.particle_count; ++i) {
        const MeshToMeshVertData& d = mapping[i];
        Vec3 velocity(0);
        for (int k = 0; k < 3; ++k) velocity += v[d.source_mesh_vert_indices[k]] * d.position_bary_and_dist[k];
        sim.v[uint32_t(i)] = next.inv_mass[i] != 0 ? velocity : Vec3(0);
        sim.p_inv_m[uint32_t(i)].p = sim.x[uint32_t(i)];
    }
    sim.has_state = 1;
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL api_instance_create(ages_plugin_ctx* ctx, const ages_cloth_instance_desc* desc,
                                          ages_cloth_instance* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    AssetEntry* asset = ctx->find_asset(desc->asset_id);
    if (!asset || asset->kind != AGES_CLOTH_BLOB_ASSET) return AGES_ERR_NOT_FOUND;
    const AssetView& view = asset->asset;
    const uint32_t asset_bones = uint32_t(view.bone_names.count);
    if ((desc->flags & ~kInstanceFlags) || desc->lod >= uint32_t(view.lod_count) || desc->bone_count == 0
        || desc->bone_count > AGES_CLOTH_MAX_BONES || !desc->bone_map || !__builtin_isfinite(desc->teleport_distance)
        || !__builtin_isfinite(desc->teleport_rotation) || desc->teleport_distance < 0.f
        || desc->teleport_rotation < 0.f)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < asset_bones; ++i)
        if (desc->bone_map[i] >= desc->bone_count) return AGES_ERR_INVALID_ARG;
    ages_result r = check_colliders(desc->colliders, desc->collider_count, desc->bone_count);
    if (r != AGES_OK) return r;
    ages_cloth_config config;
    r = validate_config(desc->config ? desc->config : view.config, &config);
    if (r != AGES_OK) return r;

    InstanceRecord* rec = ctx->host.create<InstanceRecord>(ctx->host);
    if (!rec) return AGES_ERR_OUT_OF_MEMORY;
    rec->asset_id = desc->asset_id;
    rec->user = desc->user;
    rec->config = config;
    rec->bone_count = desc->bone_count;
    rec->lod = desc->lod;
    rec->flags = desc->flags;
    rec->enabled = (desc->flags & AGES_CLOTH_INSTANCE_DISABLED) ? 0 : 1;
    rec->teleport_distance = desc->teleport_distance;
    rec->teleport_rotation = desc->teleport_rotation;
    r = AGES_ERR_OUT_OF_MEMORY;
    uint64_t id = AGES_NULL_ID;
    if (rec->bone_map.append(desc->bone_map, asset_bones))
        r = copy_colliders(*ctx, *rec, desc->colliders, desc->collider_count);
    if (r == AGES_OK) r = create_collision(*ctx, *rec, *asset);
    if (r == AGES_OK) r = setup_sim(ctx->units, *rec, *asset);
    if (r == AGES_OK) {
        id = ctx->pool.alloc();
        if (id == AGES_NULL_ID) r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r == AGES_OK && ctx->instances.size() < ctx->pool.slot_count() && !ctx->instances.resize(ctx->pool.slot_count()))
        r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        if (id != AGES_NULL_ID) ctx->pool.free(id);
        collision_destroy(rec->collision);
        ctx->host.destroy(rec);
        return r;
    }
    ctx->instances[HandlePool::index(id)] = rec;
    ++asset->users;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_instance_destroy(ages_plugin_ctx* ctx, ages_cloth_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    AssetEntry* asset = ctx->find_asset(rec->asset_id);
    if (asset && asset->users) --asset->users;
    collision_destroy(rec->collision);
    ctx->host.destroy(rec);
    ctx->instances[HandlePool::index(instance.id)] = nullptr;
    ctx->pool.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL api_instance_set_config(ages_plugin_ctx* ctx, ages_cloth_instance instance, const void* config)
{
    if (!ctx || !config) return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    ages_cloth_config c;
    ages_result r = validate_config(config, &c);
    if (r != AGES_OK) return r;
    r = collision_set_config(*rec->collision, c);
    if (r != AGES_OK) return r;
    rec->config = c;
    update_sim_config(ctx->units, *rec);
    rec->sim.constraints.xpbd = c.use_xpbd_constraints;   // the other values are read every substep
    return AGES_OK;
}

ages_result AGES_CALL api_instance_set_colliders(ages_plugin_ctx* ctx, ages_cloth_instance instance,
                                                 const ages_cloth_collider* colliders, uint32_t count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    InstanceRecord* rec = ctx->find_instance(instance.id);
    if (!rec) return AGES_ERR_INVALID_HANDLE;
    ages_result r = check_colliders(colliders, count, rec->bone_count);
    if (r == AGES_OK) r = copy_colliders(*ctx, *rec, colliders, count);
    if (r == AGES_OK) r = collision_set_colliders(*rec->collision, rec->colliders.data(), rec->colliders.size());
    return r;
}

ages_result AGES_CALL api_instances_command(ages_plugin_ctx* ctx, const ages_cloth_command* commands, uint32_t count)
{
    if (!ctx || (count && !commands)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_cloth_command& cmd = commands[i];
        InstanceRecord* rec = ctx->find_instance(cmd.instance.id);
        ages_result r = AGES_OK;
        if (!rec) {
            r = AGES_ERR_INVALID_HANDLE;
        } else if (cmd.type == AGES_CLOTH_CMD_ENABLE) {
            rec->enabled = 1;
        } else if (cmd.type == AGES_CLOTH_CMD_DISABLE) {
            rec->enabled = 0;
        } else if (cmd.type == AGES_CLOTH_CMD_RESET) {
            instance_request_reset(rec->sim);
        } else if (cmd.type == AGES_CLOTH_CMD_SET_LOD) {
            const AssetEntry* asset = ctx->find_asset(rec->asset_id);
            if (!asset || cmd.arg >= uint32_t(asset->asset.lod_count)) r = AGES_ERR_INVALID_ARG;
            else if (cmd.arg != rec->lod) r = switch_lod(*ctx, *rec, *asset, cmd.arg);
        } else {
            r = AGES_ERR_INVALID_ARG;
        }
        if (r != AGES_OK && first == AGES_OK) first = r;
    }
    return first;
}

}  // namespace cloth
}  // namespace ages
