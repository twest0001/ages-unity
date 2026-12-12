// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Collision/PBDCollisionConstraint.h
//           (FPBDCollisionConstraint, FManifoldPoint, FSavedManifoldPoint)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: one POD record per shape pair, named by body slots and shape indices.
// At most 8 manifold points are kept (mesh manifolds are reduced to 8). The head
// and the used points are saved as they are: no padding.
#ifndef AGES_PHYS_EPIC_CONSTRAINT_HPP
#define AGES_PHYS_EPIC_CONSTRAINT_HPP

#include "ages/phys/geometry.hpp"
#include "gjk/gjk_warm_start.hpp"

namespace ages {
namespace phys {

constexpr int32_t kConstraintPoints = 8;

// FManifoldPoint flags.
constexpr uint32_t kPointDisabled = 1;
constexpr uint32_t kPointInitialContact = 2;
constexpr uint32_t kPointHasAnchor = 4;      // bHasStaticFrictionAnchor
constexpr uint32_t kPointInsideCone = 8;     // bInsideStaticFrictionCone

struct ManifoldPoint {
    ContactPointf contact;       // points in each shape's space, normal in shape 1's, phi
    Vec3f initial[2];            // InitialShapeContactPoints
    Vec3f anchor[2];             // ShapeAnchorPoints
    float target_phi;
    uint32_t flags;              // kPoint*
    Vec3f impulse;               // last solve: total impulse on body 0 (kg cm/s)
};

struct SavedPoint {
    Vec3f points[2];
};

// FPBDCollisionConstraint flags.
constexpr uint32_t kConstraintProbe = 1;
constexpr uint32_t kConstraintNotify = 2;
constexpr uint32_t kConstraintCanRestore = 4;
constexpr uint32_t kConstraintNew = 8;        // IsInitialContact
constexpr uint32_t kConstraintTouching = 16;  // BEGIN was sent (or would have been, without NOTIFY)

struct ConstraintHead {
    uint32_t slot0, slot1;       // slot0 < slot1
    uint32_t shape0, shape1;
    uint64_t sort_key;           // creation order: the island solve order
    Real collision_tolerance;
    Real cull_distance;
    Vec3 last_pos_delta;         // LastShapeWorldPositionDelta
    Rotation3 last_rot_delta;    // LastShapeWorldRotationDelta
    float friction_static, friction_dynamic;
    float restitution, restitution_threshold;
    float base_friction_impulse;
    uint32_t flags;              // kConstraint*
    uint32_t num_points, num_saved;
    float normal_impulse;        // total normal impulse over the last step (kg cm/s)
    uint32_t _pad0;
};

struct Constraint {
    ConstraintHead h;
    ManifoldPoint points[kConstraintPoints];
    SavedPoint saved[kConstraintPoints];
    GjkWarmStart warm;
};

inline bool constraint_key_less(const ConstraintHead& a, const ConstraintHead& b)
{
    if (a.slot0 != b.slot0) return a.slot0 < b.slot0;
    if (a.slot1 != b.slot1) return a.slot1 < b.slot1;
    if (a.shape0 != b.shape0) return a.shape0 < b.shape0;
    return a.shape1 < b.shape1;
}

static_assert(sizeof(ManifoldPoint) == sizeof(ContactPointf) + 5 * sizeof(Vec3f) + 8, "no padding");

}  // namespace phys
}  // namespace ages

#endif
