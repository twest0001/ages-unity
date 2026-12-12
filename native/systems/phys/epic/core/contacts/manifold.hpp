// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/CollisionOneShotManifolds*.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_MANIFOLD_HPP
#define AGES_PHYS_CORE_MANIFOLD_HPP

#include "../gjk/gjk.hpp"
#include "../mesh/triangle_source.hpp"

namespace ages {
namespace phys {
namespace core {

// A contact between shape A and shape B, in A's space.
struct PairContact {
    Vec3 point_a;
    Vec3 point_b;
    Vec3 normal;    // unit, from A towards B
    Real phi;       // separation along normal
    int32_t face_index;
    ContactPointType type;
};

struct PairContacts {
    static constexpr int32_t kCapacity = 8;
    PairContact points[kCapacity];
    int32_t count = 0;
};

// One-shot manifold of two convex shapes (B placed in A's space by xf). Writes at
// most 4 points, all with phi <= cull. xf takes B's space to A's.
void convex_manifold(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, Real cull, bool single_point,
                     GjkWarmStart* warm, PairContacts& out);

// Keep the 4 points that best span the contact area; returns the new count.
// The part of b's face that lies over triangle a, projected onto it along normal.
void triangle_face_manifold(const SupportShape& a, const SupportShape& b, const RelativeXf& xf, const Vec3& normal,
                            Real cull, PairContacts& out);

int32_t reduce_contacts(PairContact* points, int32_t count);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
