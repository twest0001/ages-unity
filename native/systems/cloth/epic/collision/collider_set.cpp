// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationCollider.cpp,
//   ChaosClothingSimulationSolver.cpp (collision kinematic update, ResetCollisionStartPose,
//   ApplyPreSimulationTransforms for collision particles)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: one collider set per cloth instance on host memory; bone-attached and
// per-step world colliders only (no LOD or complex colliders); geometry is the
// tagged Shape; a collider without a previous transform is not moved by the
// pre-simulation transform, so it starts at rest.
#include "collision_math.hpp"
#include "body_collision.hpp"
#include "self_collision.hpp"
#include "shapes.hpp"
#include "ages/core/host.hpp"

#include "colliders_api.hpp"

namespace ages {
namespace cloth {

constexpr int32_t kWorldColliders = AGES_CLOTH_MAX_WORLD_COLLIDERS;
constexpr int32_t kWorldPlanes = 4096;
constexpr int32_t kWorldPoints = 12288;
constexpr uint32_t kStateMagic = 0x4C4C4F43u;   // "COLL"

struct InstanceCollision {
    Host host;
    Units units;
    Vec3 up;

    int32_t instance_count;
    int32_t instance_capacity;
    int32_t world_capacity;
    int32_t plane_capacity;     // instance + world
    int32_t point_capacity;
    int32_t instance_planes;    // used by instance colliders
    int32_t instance_points;
    int32_t plane_cursor;
    int32_t point_cursor;
    int32_t plane_limit;        // end of the region being filled
    int32_t point_limit;
    int32_t pending_planes;     // slots handed out, first index
    int32_t pending_points;

    Shape* shapes;              // [instance_count + world]
    Shape* base_shapes;         // instance shapes at scale 1
    Real* planes;
    Real* base_planes;
    Vec3* points;
    Vec3* base_points;
    Real scale;                 // scale the live instance shapes were built with

    // Collision particle arrays, [instance_count + world_capacity].
    Vec3* x;
    Rotation3* r;
    Vec3* v;
    Vec3* w;
    int32_t* bone_indices;
    RigidTransform3* base_transforms;
    RigidTransform3* old_transforms;
    RigidTransform3* transforms;
    RigidTransform3* last_subframe;
    uint8_t* collided;
    uint8_t* fresh;             // no previous transform (old = new)
    void* block;                // one allocation behind all of the above

    RigidTransform3 world_transforms[kWorldColliders];   // converted, not yet begun
    uint8_t world_types[kWorldColliders];                // types of the last step's world colliders
    int32_t world_pending;
    int32_t world_count;
    bool all_fresh;

    BodyCollision body;
    SelfCollision* self_collision;
    DebugContacts debug;
    LodView lod;
    const Real* inv_m_copy;
    Real* inv_m;
    int32_t particle_capacity;
    uint32_t record_debug;
};

namespace {

template <class T>
T* carve(uintptr_t& cursor, uint64_t count)
{
    const uint64_t align = alignof(T) > 8 ? alignof(T) : 8;
    const uintptr_t address = (cursor + align - 1) & ~static_cast<uintptr_t>(align - 1);
    T* result = reinterpret_cast<T*>(address);
    cursor = address + count * sizeof(T);
    return result;
}

void layout(InstanceCollision& c, uint8_t* base, uint8_t*& end)
{
    const uint64_t total = static_cast<uint64_t>(c.instance_capacity + c.world_capacity);
    const uint64_t instance = static_cast<uint64_t>(c.instance_capacity);
    // An integer cursor: the sizing pass runs with a null base.
    uintptr_t cursor = reinterpret_cast<uintptr_t>(base);
    c.shapes = carve<Shape>(cursor, total);
    c.base_shapes = carve<Shape>(cursor, instance);
    c.planes = carve<Real>(cursor, 4u * static_cast<uint64_t>(c.plane_capacity));
    c.base_planes = carve<Real>(cursor, 4u * static_cast<uint64_t>(c.instance_planes));
    c.points = carve<Vec3>(cursor, static_cast<uint64_t>(c.point_capacity));
    c.base_points = carve<Vec3>(cursor, static_cast<uint64_t>(c.instance_points));
    c.x = carve<Vec3>(cursor, total);
    c.r = carve<Rotation3>(cursor, total);
    c.v = carve<Vec3>(cursor, total);
    c.w = carve<Vec3>(cursor, total);
    c.bone_indices = carve<int32_t>(cursor, total);
    c.base_transforms = carve<RigidTransform3>(cursor, total);
    c.old_transforms = carve<RigidTransform3>(cursor, total);
    c.transforms = carve<RigidTransform3>(cursor, total);
    c.last_subframe = carve<RigidTransform3>(cursor, total);
    c.collided = carve<uint8_t>(cursor, total);
    c.fresh = carve<uint8_t>(cursor, total);
    end = reinterpret_cast<uint8_t*>(cursor);
}

RigidTransform3 rigid(const Rotation3& r, const Vec3& t)
{
    return RigidTransform3{r, t, Vec3(1)};
}

// The shape in the frame used for the instance (bone space, or world rest frame).
Shape build_shape(const ColliderDesc& d, const Vec3& offset)
{
    switch (d.type) {
    case AGES_CLOTH_COLLIDER_SPHERE:
        return make_sphere(d.p0 - offset, d.radius0);
    case AGES_CLOTH_COLLIDER_CAPSULE:
        return make_sphere_connection(d.p0 - offset, d.p1 - offset, d.radius0, d.radius0, Vec3(0));
    case AGES_CLOTH_COLLIDER_TAPERED_CAPSULE:
        return make_sphere_connection(d.p0 - offset, d.p1 - offset, d.radius0, d.radius1, d.one_sided_normal);
    case AGES_CLOTH_COLLIDER_BOX:
        return make_box(Vec3(0), d.half_extents);
    default: {
        Shape s{};
        s.type = ShapeType::Convex;
        return s;
    }
    }
}

// Fills the convex indices of `s` from the pending slots and builds its face table.
void finish_convex(InstanceCollision& c, Shape& s, const ColliderDesc& d)
{
    s.first_plane = c.pending_planes;
    s.plane_count = d.plane_count;
    s.first_point = c.pending_points;
    s.point_count = d.point_count;
    c.plane_cursor = c.pending_planes + d.plane_count;
    int32_t used = 0;
    if (d.point_count > 0) {
        used = convex_build_faces(c.planes + 4 * s.first_plane, d.plane_count, c.points + s.first_point, d.point_count,
                                  c.points + s.first_point + d.point_count,
                                  c.point_limit - s.first_point - d.point_count);
        if (used < 0) {
            s.point_count = 0;
            used = 0;
        }
    }
    c.point_cursor = c.pending_points + s.point_count + used;
}

void scale_instance(InstanceCollision& c, Real scale)
{
    for (int32_t i = 0; i < c.instance_count; ++i) {
        Shape s = c.base_shapes[i];
        s.p0 = s.p0 * scale;
        s.p1 = s.p1 * scale;
        s.radius0 *= scale;
        s.radius1 *= scale;
        s.half_extents = s.half_extents * scale;
        c.shapes[i] = s;
    }
    for (int32_t i = 0; i < c.instance_planes; ++i) {
        c.planes[4 * i + 3] = c.base_planes[4 * i + 3] * scale;
    }
    for (int32_t i = 0; i < c.instance_points; ++i) {
        c.points[i] = c.base_points[i] * scale;
    }
    // The face headers hold indices, not lengths.
    for (int32_t i = 0; i < c.instance_count; ++i) {
        const Shape& s = c.shapes[i];
        if (s.type == ShapeType::Convex && s.point_count > 0) {
            for (int32_t f = 0; f < s.plane_count; ++f) {
                const int32_t header = s.first_point + s.point_count + f;
                c.points[header] = c.base_points[header];
            }
        }
    }
    c.scale = scale;
}

void zero_motion(InstanceCollision& c, int32_t i)
{
    c.old_transforms[i] = c.transforms[i];
    c.x[i] = c.transforms[i].translation;
    c.r[i] = c.transforms[i].rotation;
    c.last_subframe[i] = c.transforms[i];
    c.v[i] = Vec3(0);
    c.w[i] = Vec3(0);
    c.fresh[i] = 1;
}

int32_t particle_total(const InstanceCollision& c) { return c.instance_count + c.world_count; }

bool grow_particles(InstanceCollision& c, int32_t count, const Real* inv_m)
{
    if (count > c.particle_capacity) {
        const uint64_t n = static_cast<uint64_t>(count);
        Real* new_inv_m = c.host.alloc<Real>(n, AGES_MEM_STATE);
        Vec3* positions = c.host.alloc<Vec3>(n, AGES_MEM_STATE);
        Vec3* normals = c.host.alloc<Vec3>(n, AGES_MEM_STATE);
        Real* phis = c.host.alloc<Real>(n, AGES_MEM_STATE);
        if (!new_inv_m || !positions || !normals || !phis) {
            c.host.free(new_inv_m);
            c.host.free(positions);
            c.host.free(normals);
            c.host.free(phis);
            return false;
        }
        c.host.free(c.inv_m);
        c.host.free(c.debug.positions);
        c.host.free(c.debug.normals);
        c.host.free(c.debug.phis);
        c.inv_m = new_inv_m;
        c.debug = DebugContacts{positions, normals, phis, count, 0};
        c.particle_capacity = count;
        const Parallel parallel = c.body.parallel;
        const CollisionSettings settings = c.body.settings;
        body_collision_free(c.body, c.host.api());
        if (!body_collision_init(c.body, c.host.api(), count)) {
            return false;
        }
        c.body.parallel = parallel;
        c.body.settings = settings;
    }
    if (inv_m) {
        for (int32_t i = 0; i < count; ++i) {
            c.inv_m[i] = inv_m[i];
        }
    }
    return true;
}

}  // namespace

ages_result collision_create_internal(const ages_host_api* api, const LodView& lod, const Real* inv_m, const Vec3& up,
                                      const CollisionSettings& body, const SelfCollisionSettings& self_settings,
                                      InstanceCollision** out)
{
    const Host host(api);
    InstanceCollision* c = host.create<InstanceCollision>();
    if (!c) {
        return AGES_ERR_OUT_OF_MEMORY;
    }
    __builtin_memset(static_cast<void*>(c), 0, sizeof *c);
    c->host = host;
    c->up = up;
    c->scale = 1;
    c->all_fresh = true;
    c->lod = lod;
    c->body.settings = body;
    c->body.parallel = Parallel{nullptr, 0, 0};
    if (!grow_particles(*c, lod.particle_count > 0 ? lod.particle_count : 1, nullptr)) {
        collision_destroy(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (int32_t i = 0; i < lod.particle_count; ++i) {
        c->inv_m[i] = inv_m[i];
    }
    bool failed = false;
    c->self_collision = self_collision_create(api, lod, c->inv_m, up, self_settings, failed);
    if (failed) {
        collision_destroy(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = c;
    return AGES_OK;
}

void collision_destroy(InstanceCollision* c)
{
    if (!c) {
        return;
    }
    const Host host = c->host;
    self_collision_destroy(c->self_collision);
    body_collision_free(c->body, host.api());
    host.free(c->inv_m);
    host.free(c->debug.positions);
    host.free(c->debug.normals);
    host.free(c->debug.phis);
    host.free(c->block);
    host.free(c);
}

ages_result collision_apply_settings(InstanceCollision& c, const CollisionSettings& body,
                                     const SelfCollisionSettings& self_settings)
{
    c.body.settings = body;
    if (c.self_collision && (self_settings.use_self_collisions || self_settings.use_self_collision_spheres)) {
        self_collision_set_settings(*c.self_collision, self_settings);
        return AGES_OK;
    }
    self_collision_destroy(c.self_collision);
    bool failed = false;
    c.self_collision = self_collision_create(c.host.api(), c.lod, c.inv_m, c.up, self_settings, failed);
    return failed ? AGES_ERR_OUT_OF_MEMORY : AGES_OK;
}

ages_result collision_set_lod(InstanceCollision& c, const LodView& lod, const Real* inv_m)
{
    if (lod.particle_count > 0 && !inv_m) {
        return AGES_ERR_INVALID_ARG;
    }
    SelfCollisionSettings settings{};
    // Self-collision is rebuilt for the new mesh with the settings it had.
    const bool had_self = c.self_collision != nullptr;
    if (had_self) {
        settings = self_collision_settings(*c.self_collision);
        self_collision_destroy(c.self_collision);
        c.self_collision = nullptr;
    }
    c.lod = lod;
    if (!grow_particles(c, lod.particle_count, inv_m)) {
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (had_self) {
        bool failed = false;
        c.self_collision = self_collision_create(c.host.api(), c.lod, c.inv_m, c.up, settings, failed);
        if (failed) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

Units& collision_units(InstanceCollision& c) { return c.units; }

ages_result collision_reserve(InstanceCollision& c, uint32_t collider_count, uint32_t plane_count, uint32_t point_count,
                              uint32_t world_collision)
{
    InstanceCollision next = c;
    next.instance_capacity = static_cast<int32_t>(collider_count);
    if (world_collision != ~0u) {
        next.world_capacity = world_collision ? kWorldColliders : 0;
    }
    next.instance_planes = static_cast<int32_t>(plane_count);
    // Points plus face headers and face corners (convex_face_table_bound).
    next.instance_points = static_cast<int32_t>(plane_count + 7u * point_count);
    next.plane_capacity = next.instance_planes + (next.world_capacity ? kWorldPlanes : 0);
    next.point_capacity = next.instance_points + (next.world_capacity ? kWorldPoints : 0);

    uint8_t* end = nullptr;
    layout(next, nullptr, end);
    const uint64_t bytes = reinterpret_cast<uintptr_t>(end) + 64;
    uint8_t* block = static_cast<uint8_t*>(c.host.alloc_bytes(bytes, 16, AGES_MEM_STATE));
    if (!block) {
        return AGES_ERR_OUT_OF_MEMORY;
    }
    __builtin_memset(block, 0, bytes);
    layout(next, block, end);
    next.block = block;
    c.host.free(c.block);
    next.instance_count = 0;
    next.world_count = 0;
    next.world_pending = 0;
    next.plane_cursor = 0;
    next.point_cursor = 0;
    next.plane_limit = next.instance_planes;
    next.point_limit = next.instance_points;
    next.scale = 1;
    next.all_fresh = true;
    c = next;
    return AGES_OK;
}

bool collision_slots(InstanceCollision& c, bool world, int32_t plane_count, int32_t point_count, Real** planes,
                     Vec3** points)
{
    if (!world) {
        c.plane_limit = c.instance_planes;
        c.point_limit = c.instance_points;
    }
    const int32_t need_points = point_count > 0 ? point_count + plane_count : 0;
    if (plane_count < 0 || point_count < 0 || plane_count > c.plane_limit - c.plane_cursor ||
        need_points > c.point_limit - c.point_cursor) {
        return false;
    }
    c.pending_planes = c.plane_cursor;
    c.pending_points = c.point_cursor;
    *planes = c.planes + 4 * c.plane_cursor;
    *points = c.points + c.point_cursor;
    return true;
}

bool collision_add_instance(InstanceCollision& c, const ColliderDesc& d)
{
    const int32_t i = c.instance_count;
    if (i >= c.instance_capacity) {
        return false;
    }
    Shape s = build_shape(d, Vec3(0));
    if (s.type == ShapeType::Convex) {
        finish_convex(c, s, d);
        for (int32_t k = 4 * s.first_plane; k < 4 * c.plane_cursor; ++k) {
            c.base_planes[k] = c.planes[k];
        }
        for (int32_t k = s.first_point; k < c.point_cursor; ++k) {
            c.base_points[k] = c.points[k];
        }
    }
    c.shapes[i] = s;
    c.base_shapes[i] = s;
    const bool framed = d.type == AGES_CLOTH_COLLIDER_BOX || d.type == AGES_CLOTH_COLLIDER_CONVEX;
    c.base_transforms[i] = framed ? rigid(d.rotation, d.p0) : RigidTransform3::identity();
    c.transforms[i] = c.base_transforms[i];
    c.bone_indices[i] = d.bone;
    zero_motion(c, i);
    c.instance_count = i + 1;
    return true;
}

void collision_world_begin(InstanceCollision& c)
{
    // The world region follows the instance colliders in the pools.
    c.world_pending = 0;
    c.plane_cursor = c.instance_planes;
    c.point_cursor = c.instance_points;
    c.plane_limit = c.plane_capacity;
    c.point_limit = c.point_capacity;
}

bool collision_add_world(InstanceCollision& c, const ColliderDesc& d, const RigidTransform3& world_to_solver)
{
    const int32_t j = c.world_pending;
    if (j >= c.world_capacity) {
        return false;
    }
    const int32_t i = c.instance_count + j;
    const Real scale = world_to_solver.scale.x;   // AGES-AXIS-OK: uniform solver geometry scale
    Vec3 origin = d.p0;
    if (d.type == AGES_CLOTH_COLLIDER_CAPSULE || d.type == AGES_CLOTH_COLLIDER_TAPERED_CAPSULE) {
        origin = (d.p0 + d.p1) * Real(0.5);
    }
    Shape s = build_shape(d, origin);
    if (s.type == ShapeType::Convex) {
        finish_convex(c, s, d);
    }
    s.p0 = s.p0 * scale;
    s.p1 = s.p1 * scale;
    s.radius0 *= scale;
    s.radius1 *= scale;
    s.half_extents = s.half_extents * scale;
    if (s.type == ShapeType::Convex) {
        for (int32_t k = s.first_plane; k < s.first_plane + s.plane_count; ++k) {
            c.planes[4 * k + 3] *= scale;
        }
        for (int32_t k = s.first_point; k < s.first_point + s.point_count; ++k) {
            c.points[k] = c.points[k] * scale;
        }
        // Face vertices were copied from the unscaled points.
        for (int32_t k = s.first_point + s.point_count + (s.point_count ? s.plane_count : 0); k < c.point_cursor; ++k) {
            c.points[k] = c.points[k] * scale;
        }
    }
    c.shapes[i] = s;
    RigidTransform3 t = rigid(d.rotation, origin) * world_to_solver;
    t.scale = Vec3(1);
    c.world_transforms[j] = t;
    c.world_pending = j + 1;
    return true;
}

WorldColliders collision_world_end(InstanceCollision& c, bool clamped)
{
    WorldColliders w;
    w.shapes = c.shapes ? c.shapes + c.instance_count : nullptr;
    w.transforms = c.world_transforms;
    w.count = c.world_pending;
    w.clamped = clamped ? 1u : 0u;
    return w;
}

void collision_begin_step(InstanceCollision& c, const RigidTransform3* bones, int32_t bone_count,
                          const RigidTransform3& component_to_solver, const WorldColliders* world)
{
    const Real scale = component_to_solver.scale.x;   // AGES-AXIS-OK: uniform solver geometry scale
    if (scale != c.scale) {
        scale_instance(c, scale);
    }
    for (int32_t i = 0; i < c.instance_count; ++i) {
        const int32_t bone = c.bone_indices[i];
        RigidTransform3 t = c.base_transforms[i];
        if (bone >= 0 && bone < bone_count && bones) {
            t = t * bones[bone];
        }
        t = t * component_to_solver;
        t.scale = Vec3(1);
        const bool fresh = c.all_fresh;
        c.old_transforms[i] = fresh ? t : c.transforms[i];
        c.transforms[i] = t;
        c.fresh[i] = fresh;
        if (fresh) {
            c.x[i] = t.translation;
            c.r[i] = t.rotation;
        }
    }
    int32_t count = world ? world->count : 0;
    if (count < 0 || count > c.world_capacity) {
        count = 0;
    }
    // 5.9 keeps the external collision particles (and so their motion) while their
    // number is unchanged; a changed shape type in a slot also restarts it.
    const bool same_set = !c.all_fresh && count == c.world_count;
    for (int32_t j = 0; j < count; ++j) {
        const int32_t i = c.instance_count + j;
        const RigidTransform3 t = world->transforms[j];
        const uint8_t type = static_cast<uint8_t>(c.shapes[i].type);
        const bool matched = same_set && c.world_types[j] == type;
        c.old_transforms[i] = matched ? c.transforms[i] : t;
        c.transforms[i] = t;
        c.fresh[i] = !matched;
        c.base_transforms[i] = RigidTransform3::identity();
        c.bone_indices[i] = kIndexNone;
        c.world_types[j] = type;
        if (!matched) {
            c.x[i] = t.translation;
            c.r[i] = t.rotation;
            c.v[i] = Vec3(0);
            c.w[i] = Vec3(0);
            c.last_subframe[i] = t;
        }
    }
    c.world_count = count;
    c.all_fresh = false;
}

void collision_pre_simulation_transform(InstanceCollision& c, const RigidTransform3& group_space_transform,
                                        const Vec3& delta_local_space_location)
{
    const int32_t total = particle_total(c);
    for (int32_t i = 0; i < total; ++i) {
        if (c.fresh[i]) {
            continue;
        }
        RigidTransform3 t = c.old_transforms[i] * group_space_transform;
        t.scale = Vec3(1);
        t.translation -= delta_local_space_location;
        c.old_transforms[i] = t;
        c.x[i] = t.translation;
        c.r[i] = t.rotation;
    }
}

void collision_reset_start_pose(InstanceCollision& c)
{
    const int32_t total = particle_total(c);
    for (int32_t i = 0; i < total; ++i) {
        zero_motion(c, i);
    }
}

void collision_kinematic_update(InstanceCollision& c, Real alpha, Real dt)
{
    const int32_t total = particle_total(c);
    c.debug.count = 0;
    if (!(dt > 0)) {
        return;
    }
    for (int32_t i = 0; i < total; ++i) {
        c.last_subframe[i] = rigid(c.r[i], c.x[i]);
        const Vec3 new_x = c.transforms[i].translation * alpha + c.old_transforms[i].translation * (Real(1) - alpha);
        c.v[i] = (new_x - c.x[i]) / dt;
        c.x[i] = new_x;
        const Rotation3 new_r = Rotation3::slerp(c.old_transforms[i].rotation, c.transforms[i].rotation, alpha);
        const Rotation3 delta = new_r * c.r[i].inverse();
        c.w[i] = delta.get_rotation_axis() * delta.get_angle() / dt;
        c.r[i] = new_r;
        c.collided[i] = 0;
    }
}

void collision_set_parallel(InstanceCollision& c, const Parallel& par)
{
    c.body.parallel = par;
    if (c.self_collision) {
        self_collision_set_parallel(*c.self_collision, par);
    }
}

CollisionParticlesRange collision_particles(InstanceCollision& c)
{
    CollisionParticlesRange r;
    r.size = particle_total(c);
    r.instance_collider_count = c.instance_count;
    r.x = c.x;
    r.r = c.r;
    r.v = c.v;
    r.w = c.w;
    r.bone_indices = c.bone_indices;
    r.base_transforms = c.base_transforms;
    r.old_transforms = c.old_transforms;
    r.transforms = c.transforms;
    r.last_subframe_transforms_ccd = c.last_subframe;
    r.collided = c.collided;
    return r;
}

ShapePools collision_pools(const InstanceCollision& c) { return ShapePools{c.shapes, c.planes, c.points}; }
BodyCollision* collision_body(InstanceCollision& c) { return &c.body; }
SelfCollision* collision_self(InstanceCollision& c) { return c.self_collision; }
DebugContacts* collision_debug_contacts(InstanceCollision& c) { return &c.debug; }

void collision_set_record_debug(InstanceCollision& c, uint32_t record)
{
    c.record_debug = record;
    if (c.self_collision) {
        self_collision_set_record_debug(*c.self_collision, record);
    }
}

// ---- debug lines ----------------------------------------------------------------------

namespace {

struct Wire {
    const DebugLineSink& sink;
    RigidTransform3 frame;
    void line(const Vec3& a, const Vec3& b) const
    {
        sink.line(sink.user, frame.transform_position_no_scale(a), frame.transform_position_no_scale(b),
                  AGES_CLOTH_DEBUG_COLLIDERS);
    }
    // A circle of `radius` around `center` in the plane spanned by u and v.
    void circle(const Vec3& center, const Vec3& u, const Vec3& v, Real radius) const
    {
        Vec3 previous = center + u * radius;
        for (int i = 1; i <= 16; ++i) {
            float s, cs;
            dmath::sincos(float(i) * (dmath::kTwoPi / 16.0f), &s, &cs);
            const Vec3 next = center + u * (radius * cs) + v * (radius * s);
            line(previous, next);
            previous = next;
        }
    }
};

void basis_of(const Vec3& axis, Vec3& u, Vec3& v)
{
    // Any vector not parallel to the axis: the smallest component picks it.
    const Vec3 a(rabs(axis.x), rabs(axis.y), rabs(axis.z));
    Vec3 other(0);
    if (a.x <= a.y && a.x <= a.z) {
        other.x = 1;
    } else if (a.y <= a.z) {
        other.y = 1;
    } else {
        other.z = 1;   // AGES-AXIS-OK: collider frame
    }
    u = Vec3::cross(axis, other).get_safe_normal();
    v = Vec3::cross(axis, u);
}

void wire_shape(const Wire& wire, const Shape& s, const ShapePools& pools)
{
    const Vec3 ex(1, 0, 0), ey(0, 1, 0), ez(0, 0, 1);   // AGES-AXIS-OK: collider frame
    switch (s.type) {
    case ShapeType::Sphere:
        wire.circle(s.p0, ex, ey, s.radius0);
        wire.circle(s.p0, ey, ez, s.radius0);
        wire.circle(s.p0, ez, ex, s.radius0);
        break;
    case ShapeType::Capsule:
    case ShapeType::TaperedCapsule:
    case ShapeType::TaperedCylinder: {
        const Vec3 axis = (s.p1 - s.p0).get_safe_normal();
        Vec3 u, v;
        basis_of(axis, u, v);
        wire.circle(s.p0, u, v, s.radius0);
        wire.circle(s.p1, u, v, s.radius1);
        wire.line(s.p0 + u * s.radius0, s.p1 + u * s.radius1);
        wire.line(s.p0 - u * s.radius0, s.p1 - u * s.radius1);
        wire.line(s.p0 + v * s.radius0, s.p1 + v * s.radius1);
        wire.line(s.p0 - v * s.radius0, s.p1 - v * s.radius1);
        break;
    }
    case ShapeType::Box: {
        const Vec3& h = s.half_extents;
        for (int axis = 0; axis < 3; ++axis) {
            const int b = (axis + 1) % 3, c = (axis + 2) % 3;
            for (int k = 0; k < 4; ++k) {
                Vec3 from = s.p0;
                from[b] += (k & 1) ? h[b] : -h[b];
                from[c] += (k & 2) ? h[c] : -h[c];
                Vec3 to = from;
                from[axis] -= h[axis];
                to[axis] += h[axis];
                wire.line(from, to);
            }
        }
        break;
    }
    case ShapeType::Convex:
        if (s.point_count > 0) {
            const Vec3* table = pools.points + s.first_point + s.point_count;
            for (int32_t f = 0; f < s.plane_count; ++f) {
                const int32_t n = static_cast<int32_t>(table[f].y);
                const Vec3* face = pools.points + s.first_point + static_cast<int32_t>(table[f].x);
                for (int32_t k = 0; k < n; ++k) {
                    wire.line(face[k], face[(k + 1) % n]);
                }
            }
        }
        break;
    case ShapeType::Union:
        for (int32_t i = 0; i < static_cast<int32_t>(s.child_count); ++i) {
            wire_shape(wire, pools.shapes[s.first_child + i], pools);
        }
        break;
    }
}

}  // namespace

void collision_debug_lines(const InstanceCollision& c, uint32_t what, const DebugLineSink& sink)
{
    if (!sink.line) {
        return;
    }
    const ShapePools pools = collision_pools(c);
    if (what & AGES_CLOTH_DEBUG_COLLIDERS) {
        const int32_t total = particle_total(c);
        for (int32_t i = 0; i < total; ++i) {
            const Wire wire{sink, rigid(c.r[i], c.x[i])};
            wire_shape(wire, c.shapes[i], pools);
        }
    }
    if (what & AGES_CLOTH_DEBUG_CONTACTS) {
        for (int32_t i = 0; i < c.debug.count; ++i) {
            sink.line(sink.user, c.debug.positions[i], c.debug.positions[i] + c.debug.normals[i] * Real(5),
                      AGES_CLOTH_DEBUG_CONTACTS);
        }
    }
    if ((what & AGES_CLOTH_DEBUG_SELF_COLLISION) && c.self_collision) {
        self_collision_debug_lines(*c.self_collision, sink);
    }
}

// ---- state --------------------------------------------------------------------------

namespace {

constexpr uint64_t kStateHeader = 16;
constexpr uint64_t kStateEntry = 18 * 4;

void put(uint8_t*& out, const void* data, uint64_t size)
{
    __builtin_memcpy(out, data, size);
    out += size;
}

void get(const uint8_t*& in, void* data, uint64_t size)
{
    __builtin_memcpy(data, in, size);
    in += size;
}

}  // namespace

uint64_t collision_state_size(const InstanceCollision& c)
{
    return kStateHeader + kStateEntry * static_cast<uint64_t>(particle_total(c));
}

void collision_state_write(const InstanceCollision& c, void* out)
{
    uint8_t* p = static_cast<uint8_t*>(out);
    const uint32_t header[4] = {kStateMagic, static_cast<uint32_t>(c.instance_count),
                                static_cast<uint32_t>(c.world_count), c.all_fresh ? 1u : 0u};
    put(p, header, sizeof header);
    const int32_t total = particle_total(c);
    for (int32_t i = 0; i < total; ++i) {
        const RigidTransform3& t = c.transforms[i];
        const uint32_t type = static_cast<uint32_t>(c.shapes[i].type);
        put(p, &t.rotation, 16);
        put(p, &t.translation, 12);
        put(p, &c.x[i], 12);
        put(p, &c.r[i], 16);
        put(p, &t.scale, 12);
        put(p, &type, 4);
    }
}

ages_result collision_state_read(InstanceCollision& c, const void* data, uint64_t size)
{
    if (!data || size < kStateHeader) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t header[4];
    get(p, header, sizeof header);
    if (header[0] != kStateMagic || header[1] != static_cast<uint32_t>(c.instance_count) ||
        header[2] > static_cast<uint32_t>(c.world_capacity) ||
        size != kStateHeader + kStateEntry * (static_cast<uint64_t>(header[1]) + header[2])) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const int32_t total = c.instance_count + static_cast<int32_t>(header[2]);
    const uint8_t* check = p;
    for (uint64_t k = 0; k < static_cast<uint64_t>(total) * (kStateEntry / 4); ++k) {
        float f;
        get(check, &f, 4);
        if (k % (kStateEntry / 4) != kStateEntry / 4 - 1 && !__builtin_isfinite(f)) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    for (int32_t i = 0; i < total; ++i) {
        RigidTransform3& t = c.transforms[i];
        uint32_t type = 0;
        get(p, &t.rotation, 16);
        get(p, &t.translation, 12);
        get(p, &c.x[i], 12);
        get(p, &c.r[i], 16);
        get(p, &t.scale, 12);
        get(p, &type, 4);
        c.old_transforms[i] = t;
        c.last_subframe[i] = t;
        c.v[i] = Vec3(0);
        c.w[i] = Vec3(0);
        c.fresh[i] = 0;
        if (i >= c.instance_count) {
            c.world_types[i - c.instance_count] = static_cast<uint8_t>(type);
        }
    }
    c.world_count = static_cast<int32_t>(header[2]);
    c.all_fresh = header[3] != 0;
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
