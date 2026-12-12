// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDSoftBodyCollisionConstraint.cpp,
//   PBDPlanarConstraints.cpp, PerParticlePBDCollisionConstraint.cpp (ReflectOneSidedCollision)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: simple colliders only (no level sets, skinned triangle meshes, inner or
// per-particle thickness, linear system); PhysicsParallelFor -> parallel_chunks;
// debug contacts are recorded by a serial pass instead of under a critical section;
// PhysicsParallelFor over planar constraints is a per-particle flag array.
#include <stddef.h>

#include "body_collision.hpp"

#include "collision_math.hpp"
#include "shapes.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace cloth {

namespace {

struct ApplyContext {
    BodyCollision* self;
    ParticlesRange* particles;
    const CollisionParticlesRange* colliders;
    const ShapePools* pools;
    Real dt;
    bool with_friction;
    bool generate_planar;       // gather planes while colliding
    DebugContacts* debug;
    const int32_t* near_list;   // the colliders near the cloth this iteration, ascending; null tests every collider
    int32_t near_count;
    const Vec3* near_min;       // per near collider: its world box grown by the thickness (a particle outside it cannot touch)
    const Vec3* near_max;
};

constexpr uint32_t kGrain = 128;

void add_debug(DebugContacts* debug, const Vec3& position, const Vec3& normal, Real phi)
{
    if (debug->count < debug->capacity) {
        debug->positions[debug->count] = position;
        debug->normals[debug->count] = normal;
        debug->phis[debug->count] = phi;
        ++debug->count;
    }
}

// 5.9 ApplyFrictionAndReturnVelocity.
void apply_friction(Vec3& p, const Vec3& x, const Vec3& normal, Real max_correction, Real dt, const Vec3& collider_x,
                    const Vec3& collider_v, const Vec3& collider_w, Vec3& out_velocity)
{
    const Vec3 to_point = p - collider_x;
    out_velocity = collider_v + Vec3::cross(collider_w, to_point);
    const Vec3 relative = (p - x) - out_velocity * dt;
    const Vec3 tangent = relative - normal * Vec3::dot(relative, normal);
    const Real tangent_length = tangent.size();
    if (tangent_length >= kSmallNumber) {
        const Real correction = rmin(max_correction, tangent_length);
        p -= tangent * (correction / tangent_length);
    }
}

// 5.9 ReflectOneSidedCollision: split capsules push out on the side of the plane normal.
void reflect_one_sided(const Vec3& p, const Vec3& plane_normal, const Vec3& origin, Real& penetration, Vec3& normal)
{
    Vec3 p_new = p + normal * penetration;
    const Real projection = Vec3::dot(p_new - origin, plane_normal);
    if (projection >= 0) {
        return;
    }
    p_new -= plane_normal * (Real(2) * projection);
    normal = p_new - p;
    penetration = normal.size();
    normal = penetration > kSmallNumber ? normal / penetration : Vec3(0);
}

void set_collided(const CollisionParticlesRange& colliders, int32_t i)
{
    __atomic_store_n(&colliders.collided[i], uint8_t(1), __ATOMIC_RELAXED);
}

// 5.9 ApplySimpleInternal for one particle.
void collide_particle(const ApplyContext& c, int32_t index)
{
    BodyCollision& self = *c.self;
    PAndInvM& particle = c.particles->p_inv_m[index];
    if (particle.inv_m == 0) {
        return;
    }
    const CollisionParticlesRange& colliders = *c.colliders;
    const Vec3 x = c.particles->x[index];
    const Real thickness = self.settings.collision_thickness;
    const int32_t count = c.near_list ? c.near_count : colliders.size;
    for (int32_t k = 0; k < count; ++k) {
        const int32_t i = c.near_list ? c.near_list[k] : k;
        if (c.near_list) {
            const Vec3 p = particle.p;
            if (p.x < c.near_min[k].x || p.x > c.near_max[k].x || p.y < c.near_min[k].y || p.y > c.near_max[k].y
                || p.z < c.near_min[k].z || p.z > c.near_max[k].z)
                continue;
        }
        const Shape& shape = c.pools->shapes[i];
        const Rotation3 rotation = colliders.r[i];
        const Vec3 origin = colliders.x[i];
        const Vec3 local = rotation.unrotate_vector(particle.p - origin);
        Vec3 normal;
        const Real phi = phi_with_normal(shape, *c.pools, local, normal);
        Real penetration = thickness - phi;
        if (!(penetration > 0)) {
            continue;
        }
        if (shape.type == ShapeType::TaperedCapsule && shape.one_sided) {
            reflect_one_sided(local, shape.one_sided_normal, shape.p0, penetration, normal);
        }
        const Vec3 normal_world = rotation.rotate_vector(normal);
        if (c.debug) {
            set_collided(colliders, i);
            add_debug(c.debug, particle.p, normal_world, phi);
        }
        particle.p += normal_world * penetration;
        if (c.generate_planar) {
            // The last collider of a particle wins.
            self.has_planar[index] = 1;
            self.planar_positions[index] = particle.p;
            self.planar_normals[index] = normal_world;
            self.planar_velocities[index] = Vec3(0);
        }
        if (c.with_friction) {
            Vec3 velocity;
            apply_friction(particle.p, x, normal_world, penetration * self.settings.friction_coefficient, c.dt, origin,
                           colliders.v[i], colliders.w[i], velocity);
            if (c.generate_planar) {
                self.planar_velocities[index] = velocity;
            }
        }
    }
}

// 5.9 ApplyInternalCCD for one particle.
void collide_particle_ccd(const ApplyContext& c, int32_t index)
{
    PAndInvM& particle = c.particles->p_inv_m[index];
    if (particle.inv_m == 0) {
        return;
    }
    const CollisionParticlesRange& colliders = *c.colliders;
    const Vec3 x = c.particles->x[index];
    const Real thickness = c.self->settings.collision_thickness;
    for (int32_t i = 0; i < colliders.size; ++i) {
        const Shape& shape = c.pools->shapes[i];
        const Rotation3 rotation = colliders.r[i];
        const Vec3 origin = colliders.x[i];
        const RigidTransform3& last = colliders.last_subframe_transforms_ccd[i];
        const Vec3 start = last.inverse_transform_position_no_scale(x);
        const Vec3 end = rotation.unrotate_vector(particle.p - origin);
        Vec3 point;
        if (!find_closest_intersection(shape, *c.pools, start, end, thickness, point)) {
            continue;
        }
        Vec3 normal;
        phi_with_normal(shape, *c.pools, point, normal);
        const Vec3 normal_world = rotation.rotate_vector(normal);
        const Vec3 contact_world = rotation.rotate_vector(point) + origin;
        if (c.debug) {
            set_collided(colliders, i);
            add_debug(c.debug, contact_world, normal_world, 0);
        }
        const Vec3 direction = contact_world - particle.p;
        const Real penetration = rmax(0, Vec3::dot(normal_world, direction)) + kThreshPointOnPlane;
        particle.p += normal_world * penetration;
        if (c.with_friction) {
            Vec3 velocity;
            apply_friction(particle.p, x, normal_world, penetration * c.self->settings.friction_coefficient, c.dt, origin,
                           colliders.v[i], colliders.w[i], velocity);
        }
    }
}

void collide_chunk(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const ApplyContext& c = *static_cast<const ApplyContext*>(user);
    for (uint32_t i = begin; i < end; ++i) {
        collide_particle(c, static_cast<int32_t>(i));
    }
}

void ccd_chunk(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const ApplyContext& c = *static_cast<const ApplyContext*>(user);
    for (uint32_t i = begin; i < end; ++i) {
        collide_particle_ccd(c, static_cast<int32_t>(i));
    }
}

// 5.9 FPBDPlanarConstraints::Apply.
void apply_planar(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    const ApplyContext& c = *static_cast<const ApplyContext*>(user);
    const BodyCollision& self = *c.self;
    const Real friction = self.settings.friction_coefficient;
    for (uint32_t i = begin; i < end; ++i) {
        if (!self.has_planar[i]) {
            continue;
        }
        PAndInvM& particle = c.particles->p_inv_m[i];
        if (!(particle.inv_m > 0)) {
            continue;
        }
        const Vec3 normal = self.planar_normals[i];
        const Real penetration = Vec3::dot(self.planar_positions[i] - particle.p, normal);
        if (!(penetration > 0)) {
            continue;
        }
        particle.p += normal * penetration;
        if (c.with_friction) {
            const Vec3 relative = particle.p - c.particles->x[i] - self.planar_velocities[i] * c.dt;
            const Vec3 tangent = relative - normal * Vec3::dot(relative, normal);
            const Real tangent_length = tangent.size();
            if (tangent_length >= kSmallNumber) {
                const Real correction = rmin(friction * penetration, tangent_length);
                particle.p -= tangent * (correction / tangent_length);
            }
        }
    }
}

}  // namespace

bool body_collision_init(BodyCollision& self, const ages_host_api* api, int32_t particle_count)
{
    const Host host(api);
    self.particle_capacity = 0;
    self.has_planar = host.alloc<uint8_t>(static_cast<uint64_t>(particle_count), AGES_MEM_STATE);
    self.planar_positions = host.alloc<Vec3>(static_cast<uint64_t>(particle_count), AGES_MEM_STATE);
    self.planar_normals = host.alloc<Vec3>(static_cast<uint64_t>(particle_count), AGES_MEM_STATE);
    self.planar_velocities = host.alloc<Vec3>(static_cast<uint64_t>(particle_count), AGES_MEM_STATE);
    if (particle_count > 0 &&
        (!self.has_planar || !self.planar_positions || !self.planar_normals || !self.planar_velocities)) {
        body_collision_free(self, api);
        return false;
    }
    self.particle_capacity = particle_count;
    return true;
}

void body_collision_free(BodyCollision& self, const ages_host_api* api)
{
    const Host host(api);
    host.free(self.has_planar);
    host.free(self.planar_positions);
    host.free(self.planar_normals);
    host.free(self.planar_velocities);
    self.has_planar = nullptr;
    self.planar_positions = nullptr;
    self.planar_normals = nullptr;
    self.planar_velocities = nullptr;
    self.particle_capacity = 0;
}

void body_collision_apply(BodyCollision& self, ParticlesRange& particles, const CollisionParticlesRange& colliders,
                          const ShapePools& pools, const StepContext& ctx, bool generate_planar, DebugContacts* debug)
{
    if (colliders.size <= 0 || particles.size <= 0 || particles.size > self.particle_capacity) {
        return;
    }
    ApplyContext c;
    c.self = &self;
    c.particles = &particles;
    c.colliders = &colliders;
    c.pools = &pools;
    c.dt = ctx.dt;
    c.with_friction = self.settings.friction_coefficient > kKindaSmallNumber;
    c.generate_planar = false;
    c.debug = debug;
    c.near_list = nullptr;
    c.near_count = 0;
    c.near_min = c.near_max = nullptr;

    // Only the colliders that can reach the cloth are tested against every particle: a curtain by a hall of
    // columns met all of them, every particle, every iteration. A collider is skipped when its world box is
    // farther from the cloth's box than the thickness plus a pad (a tenth of the cloth's size), so a particle
    // would have to move more than that inside one substep to be missed.
    constexpr int32_t kMaxNear = 512;
    int32_t near_list[kMaxNear];
    Vec3 near_min[kMaxNear], near_max[kMaxNear];
    if (!self.settings.use_ccd && colliders.size > 1 && colliders.size <= kMaxNear) {
        AABB3 cloth = AABB3::empty_aabb();
        for (int32_t i = 0; i < particles.size; ++i) cloth.grow_to_include(particles.p_inv_m[i].p);
        const Vec3 extent = cloth.max - cloth.min;
        const Real pad = self.settings.collision_thickness * 2 + (extent.x + extent.y + extent.z) * Real(0.1);
        int32_t n = 0;
        for (int32_t i = 0; i < colliders.size; ++i) {
            const AABB3 local = shape_bounds(c.pools->shapes[i], pools);
            const Vec3 centre = (local.min + local.max) * Real(0.5), half = (local.max - local.min) * Real(0.5);
            const Rotation3 r = colliders.r[i];
            // Rotated box: the centre moves and the half extents become the sum of each rotated axis.
            const Vec3 ax = r.rotate_vector(Vec3(half.x, 0, 0)), ay = r.rotate_vector(Vec3(0, half.y, 0)), az = r.rotate_vector(Vec3(0, 0, half.z));
            const Vec3 world_half(rabs(ax.x) + rabs(ay.x) + rabs(az.x), rabs(ax.y) + rabs(ay.y) + rabs(az.y),
                                  rabs(ax.z) + rabs(ay.z) + rabs(az.z));
            const Vec3 world_centre = r.rotate_vector(centre) + colliders.x[i];
            const Real reach = self.settings.collision_thickness + pad;
            const bool far = world_centre.x - world_half.x > cloth.max.x + reach || world_centre.x + world_half.x < cloth.min.x - reach
                || world_centre.y - world_half.y > cloth.max.y + reach || world_centre.y + world_half.y < cloth.min.y - reach
                || world_centre.z - world_half.z > cloth.max.z + reach || world_centre.z + world_half.z < cloth.min.z - reach;
            if (far) continue;
            near_min[n] = world_centre - world_half - Vec3(self.settings.collision_thickness);
            near_max[n] = world_centre + world_half + Vec3(self.settings.collision_thickness);
            near_list[n++] = i;
        }
        c.near_list = near_list;
        c.near_count = n;
        c.near_min = near_min;
        c.near_max = near_max;
    }

    // Contacts are appended in particle order, so a recording pass is serial.
    Parallel parallel = self.parallel;
    if (debug) {
        parallel.host = nullptr;
    }
    const uint32_t count = static_cast<uint32_t>(particles.size);

    if (self.settings.use_ccd) {
        parallel_chunks(parallel, count, kGrain, ccd_chunk, &c);
        return;
    }
    // 5.9 uses the planar constraint only with more than one PBD iteration.
    if (ctx.num_pbd_iterations <= 1) {
        parallel_chunks(parallel, count, kGrain, collide_chunk, &c);
        return;
    }
    const bool planar = self.settings.use_planar_constraint_for_simple_colliders != 0;
    const bool generate = generate_planar && ctx.current_pbd_iteration == 0;
    if (generate) {
        __builtin_memset(self.has_planar, 0, static_cast<size_t>(particles.size));
        c.generate_planar = planar;
        parallel_chunks(parallel, count, kGrain, collide_chunk, &c);
        return;
    }
    if (!planar) {
        parallel_chunks(parallel, count, kGrain, collide_chunk, &c);
        return;
    }
    parallel_chunks(parallel, count, kGrain, apply_planar, &c);
}

}  // namespace cloth
}  // namespace ages
