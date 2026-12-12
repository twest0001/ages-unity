// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDSoftBodyCollisionConstraint.h,
//   PerParticlePBDCollisionConstraint.h, PBDCollisionSpringConstraints.h, PBDTriangleMeshCollisions.h,
//   PBDTriangleMeshIntersections.h, PBDSelfCollisionSphereConstraints.h, TaperedCapsule.h, TaperedCylinder.h,
//   Sphere.h, Capsule.h, Box.h, Convex.h (PhiWithNormal), ImplicitObjectUnion.h;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationCollider.cpp (shape building)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// cloth internal contract (lead-owned). The seam between Track A (evolution) and
// Track B (collision): collider geometry with signed distance, the body-collision
// constraint and the self-collision constraints. In 5.9 these are Chaos implicit
// objects (FImplicitObjectPtr, virtual PhiWithNormal) and shared-pointer constraint
// classes called through TFunction rules. Here geometry is a tagged value type
// with no virtuals, and each constraint is a plain struct the evolution calls in
// the 5.9 rule order (DESIGN section 5.4). Track B owns the implementations in
// epic/collision/**; no allocation inside apply/init (scratch comes from the
// caller), no threads, results independent of worker count.
#ifndef AGES_CLOTH_COLLIDERS_HPP
#define AGES_CLOTH_COLLIDERS_HPP

#include "ages/cloth/particles.hpp"

namespace ages {
namespace cloth {

// The shapes 5.9's clothing collider builds (FClothingSimulationCollider::FLODData::Add):
// a sphere connection of two different radii becomes a tapered capsule, or, for the
// legacy path, a union of a tapered cylinder and its two end spheres.
enum class ShapeType : uint8_t {
    Sphere = 0,
    Capsule = 1,
    TaperedCapsule = 2,
    TaperedCylinder = 3,
    Box = 4,
    Convex = 5,
    Union = 6,          // children in [first_child, first_child + child_count) of the instance's shape pool
};

struct Shape {
    ShapeType type;
    uint8_t one_sided;          // TaperedCapsule with a one-sided plane normal
    uint16_t child_count;       // Union
    int32_t first_child;        // Union
    Vec3 p0;                    // centre / segment start / box centre (collider frame, internal cm)
    Vec3 p1;                    // segment end
    Real radius0;
    Real radius1;
    Vec3 half_extents;          // Box (axis-aligned in the collider frame, which carries the box rotation)
    Vec3 one_sided_normal;
    int32_t first_plane;        // Convex: planes in the instance's plane pool (normal, distance)
    int32_t plane_count;
    int32_t first_point;        // Convex: surface points (optional)
    int32_t point_count;
};

struct ShapePools {             // per instance; owned by Track B's collider set
    const Shape* shapes;        // every shape, index = collision particle index, then Union children
    const Real* planes;         // 4 floats per plane
    const Vec3* points;
};

// Signed distance from `local_point` (collider frame) to the surface, negative
// inside, and the outward unit normal (5.9 FImplicitObject::PhiWithNormal for each
// shape type, Union = the minimum over children).
Real phi_with_normal(const Shape& shape, const ShapePools& pools, const Vec3& local_point, Vec3& out_normal);
AABB3 shape_bounds(const Shape& shape, const ShapePools& pools);

// Body collision (5.9 FPBDSoftBodyCollisionConstraint with simple colliders, its CCD
// path and FPBDPlanarConstraints friction), one per instance.
struct CollisionSettings {
    Real collision_thickness;   // internal cm
    Real friction_coefficient;
    Real proximity_stiffness;   // 5.9 default
    uint32_t use_ccd;
    uint32_t use_planar_constraint_for_simple_colliders; // 5.9 bDefaultUsePlanarConstraintForSimpleColliders (false)
    uint32_t write_debug_contacts;                        // fill DebugContacts for debug_lines
};

struct DebugContacts {          // capacity-bounded, filled only when requested
    Vec3* positions;
    Vec3* normals;
    Real* phis;
    int32_t capacity;
    int32_t count;
};

struct BodyCollision;           // Track B: settings, per-particle thickness, planar-constraint scratch

// The per-iteration collision rule (5.9 AddPerIterationCollisionPBDConstraintRule):
// called after the per-iteration PBD rules, every iteration. With one PBD iteration
// 5.9 skips the planar constraint; the caller passes generate_planar accordingly.
void body_collision_apply(BodyCollision& self, ParticlesRange& particles, const CollisionParticlesRange& colliders,
                          const ShapePools& pools, const StepContext& ctx, bool generate_planar, DebugContacts* debug);

// Self-collision (5.9 FPBDTriangleMeshCollisions = init, FPBDCollisionSpringConstraints
// = per-iteration apply, FPBDTriangleMeshIntersections = pre/post substep contour
// minimization, FPBDSelfCollisionSphereConstraints = the sphere variant).
struct SelfCollision;           // Track B: spatial hash, proximity lists, scratch per instance

// Post-initial-guess init (5.9 AddPostInitialGuessParallelInitRule); skipped on
// substeps where ctx.detect_self_collisions is 0. Deterministic: 5.9 appends
// contacts under a critical section; here each range writes its own slice and the
// slices are merged in range order, then sorted by (vertex, triangle) key.
void self_collision_init(SelfCollision& self, const ParticlesRange& particles, const StepContext& ctx);
void self_collision_apply(SelfCollision& self, ParticlesRange& particles, const StepContext& ctx);   // per iteration
void self_intersection_pre_substep(SelfCollision& self, ParticlesRange& particles, const StepContext& ctx);
void self_intersection_post_substep(SelfCollision& self, ParticlesRange& particles, const StepContext& ctx);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_COLLIDERS_HPP
