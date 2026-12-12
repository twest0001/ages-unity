// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// colliders_api.cpp - the part of colliders_api.hpp that reads the public structs:
// validation and the conversion from host units to the internal scale. The collider
// and collision code itself is under epic/collision.
#include <string.h>

#include "colliders_api.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr Real kProximityStiffness = 100;   // 5.9 DefaultProximityStiffness, used by the force-based path only

bool finite(float v) { return __builtin_isfinite(v) != 0; }
bool finite3(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool unit_quat(const ages_quat& q)
{
    const float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return finite(n) && n > 1.0f - 2.0e-3f && n < 1.0f + 2.0e-3f;
}

CollisionSettings body_settings(const ages_cloth_config& config, const Units& units)
{
    CollisionSettings s;
    memset(&s, 0, sizeof s);
    s.collision_thickness = units.length_in(config.collision_thickness);
    s.friction_coefficient = config.friction_coefficient;
    s.proximity_stiffness = kProximityStiffness;
    s.use_ccd = config.use_ccd != 0;
    s.use_planar_constraint_for_simple_colliders = 0;   // 5.9 cloth never sets it
    return s;
}

SelfCollisionSettings self_settings(const ages_cloth_config& config, const Units& units)
{
    SelfCollisionSettings s;
    memset(&s, 0, sizeof s);
    s.use_self_collisions = config.use_self_collisions != 0;
    s.use_self_intersections = config.use_self_intersections != 0;
    s.use_self_collision_spheres = config.use_self_collision_spheres != 0;
    s.thickness = units.length_in(config.self_collision_thickness);
    s.friction_coefficient = config.self_collision_friction;
    s.sphere_radius = units.length_in(config.self_collision_sphere_radius);
    s.sphere_stiffness = config.self_collision_sphere_stiffness;
    s.sphere_radius_cull_multiplier = config.self_collision_sphere_radius_cull_multiplier;
    return s;
}

// Converts one validated public collider, writing its planes and points into the
// object. Returns false when it does not fit.
bool convert(InstanceCollision& c, const ages_cloth_collider& in, bool world, ColliderDesc& out)
{
    const Units& units = collision_units(c);
    memset(static_cast<void*>(&out), 0, sizeof out);
    out.type = in.type;
    out.bone = world || in.bone == static_cast<uint32_t>(AGES_CLOTH_INDEX_NONE) ? kIndexNone : static_cast<int32_t>(in.bone);
    out.flags = in.flags;
    out.p0 = units.vec_in(in.p0);
    out.p1 = units.vec_in(in.p1);
    out.radius0 = units.length_in(in.radius0);
    out.radius1 = units.length_in(in.radius1);
    out.rotation = Rotation3::identity();
    if (in.type == AGES_CLOTH_COLLIDER_BOX || in.type == AGES_CLOTH_COLLIDER_CONVEX) {
        out.rotation = Rotation3::from_ages(in.rotation);
    }
    out.half_extents = units.vec_in(in.half_extents);
    if (in.flags & AGES_CLOTH_COLLIDER_ONE_SIDED) {
        out.one_sided_normal = Units::dir_in(in.one_sided_normal);
    }
    if (in.type != AGES_CLOTH_COLLIDER_CONVEX) {
        return true;
    }
    Real* planes = nullptr;
    Vec3* points = nullptr;
    const int32_t plane_count = static_cast<int32_t>(in.plane_count);
    int32_t point_count = in.points ? static_cast<int32_t>(in.point_count) : 0;
    if (!collision_slots(c, world, plane_count, point_count, &planes, &points)) {
        // Without room for the points the planes still describe the hull.
        point_count = 0;
        if (!collision_slots(c, world, plane_count, point_count, &planes, &points)) {
            return false;
        }
    }
    for (int32_t i = 0; i < plane_count; ++i) {
        planes[4 * i] = in.planes[i].x;
        planes[4 * i + 1] = in.planes[i].y;
        planes[4 * i + 2] = in.planes[i].z;
        planes[4 * i + 3] = units.length_in(in.planes[i].w);
    }
    for (int32_t i = 0; i < point_count; ++i) {
        points[i] = units.vec_in(in.points[i]);
    }
    out.plane_count = plane_count;
    out.point_count = point_count;
    return true;
}

}  // namespace

ages_result validate_collider(const ages_cloth_collider& c, uint32_t bone_count, bool world)
{
    const uint32_t known_flags = AGES_CLOTH_COLLIDER_ONE_SIDED | AGES_CLOTH_COLLIDER_DISABLED;
    if (c.type < AGES_CLOTH_COLLIDER_SPHERE || c.type > AGES_CLOTH_COLLIDER_CONVEX || (c.flags & ~known_flags) != 0) {
        return AGES_ERR_INVALID_ARG;
    }
    if (!world && c.bone != static_cast<uint32_t>(AGES_CLOTH_INDEX_NONE) && c.bone >= bone_count) {
        return AGES_ERR_INVALID_ARG;
    }
    if (!finite3(c.p0) || !finite3(c.p1) || !finite(c.radius0) || !finite(c.radius1) || c.radius0 < 0 || c.radius1 < 0 ||
        !finite3(c.half_extents) || c.half_extents.x < 0 || c.half_extents.y < 0 || c.half_extents.z < 0) {
        return AGES_ERR_INVALID_ARG;
    }
    if ((c.type == AGES_CLOTH_COLLIDER_BOX || c.type == AGES_CLOTH_COLLIDER_CONVEX) && !unit_quat(c.rotation)) {
        return AGES_ERR_INVALID_ARG;
    }
    if ((c.flags & AGES_CLOTH_COLLIDER_ONE_SIDED) && !finite3(c.one_sided_normal)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (c.type == AGES_CLOTH_COLLIDER_CONVEX) {
        if (c.plane_count < 4 || c.plane_count > AGES_CLOTH_MAX_CONVEX_PLANES || !c.planes ||
            c.point_count > AGES_CLOTH_MAX_CONVEX_POINTS || (c.point_count && !c.points)) {
            return AGES_ERR_INVALID_ARG;
        }
        for (uint32_t i = 0; i < c.plane_count; ++i) {
            const ages_cloth_vec4& p = c.planes[i];
            const float n = p.x * p.x + p.y * p.y + p.z * p.z;
            if (!finite(p.w) || !finite(n) || !(n > 1.0f - 2.0e-3f && n < 1.0f + 2.0e-3f)) {
                return AGES_ERR_INVALID_ARG;
            }
        }
        for (uint32_t i = 0; i < c.point_count; ++i) {
            if (!finite3(c.points[i])) {
                return AGES_ERR_INVALID_ARG;
            }
        }
    }
    return AGES_OK;
}

ages_result collision_set_colliders(InstanceCollision& c, const ages_cloth_collider* colliders, uint32_t count)
{
    if (count > AGES_CLOTH_MAX_COLLIDERS || (count && !colliders)) {
        return AGES_ERR_INVALID_ARG;
    }
    uint32_t enabled = 0;
    uint32_t planes = 0;
    uint32_t points = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (colliders[i].flags & AGES_CLOTH_COLLIDER_DISABLED) {
            continue;
        }
        ++enabled;
        if (colliders[i].type == AGES_CLOTH_COLLIDER_CONVEX) {
            planes += colliders[i].plane_count;
            points += colliders[i].points ? colliders[i].point_count : 0;
        }
    }
    const ages_result result = collision_reserve(c, enabled, planes, points, ~0u);
    if (result != AGES_OK) {
        return result;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (colliders[i].flags & AGES_CLOTH_COLLIDER_DISABLED) {
            continue;
        }
        ColliderDesc desc;
        if (!convert(c, colliders[i], false, desc) || !collision_add_instance(c, desc)) {
            return AGES_ERR_INVALID_ARG;
        }
    }
    return AGES_OK;
}

ages_result collision_create(const CollisionCreateDesc& desc, InstanceCollision** out)
{
    if (!out || !desc.host || !desc.config || !desc.lod || (desc.lod->particle_count > 0 && !desc.inv_m)) {
        return AGES_ERR_INVALID_ARG;
    }
    *out = nullptr;
    InstanceCollision* c = nullptr;
    ages_result result = collision_create_internal(desc.host, *desc.lod, desc.inv_m, desc.units.up,
                                                   body_settings(*desc.config, desc.units),
                                                   self_settings(*desc.config, desc.units), &c);
    if (result != AGES_OK) {
        return result;
    }
    collision_units(*c) = desc.units;
    result = collision_reserve(*c, 0, 0, 0, desc.world_collision ? 1 : 0);
    if (result == AGES_OK) {
        result = collision_set_colliders(*c, desc.colliders, desc.collider_count);
    }
    if (result != AGES_OK) {
        collision_destroy(c);
        return result;
    }
    *out = c;
    return AGES_OK;
}

ages_result collision_set_config(InstanceCollision& c, const ages_cloth_config& config)
{
    const Units& units = collision_units(c);
    return collision_apply_settings(c, body_settings(config, units), self_settings(config, units));
}

WorldColliders collision_convert_world(InstanceCollision& c, const ages_cloth_collider* colliders, uint32_t count,
                                       const RigidTransform3& world_to_solver)
{
    collision_world_begin(c);
    bool clamped = false;
    for (uint32_t i = 0; colliders && i < count; ++i) {
        const ages_cloth_collider& in = colliders[i];
        if (in.flags & AGES_CLOTH_COLLIDER_DISABLED) {
            continue;
        }
        ColliderDesc desc;
        if (validate_collider(in, 0, true) != AGES_OK) {
            continue;
        }
        if (!convert(c, in, true, desc) || !collision_add_world(c, desc, world_to_solver)) {
            clamped = true;
        }
    }
    return collision_world_end(c, clamped);
}

}  // namespace cloth
}  // namespace ages
