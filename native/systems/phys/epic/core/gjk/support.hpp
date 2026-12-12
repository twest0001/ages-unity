// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GJKShape.h, Sphere.h, Capsule.h, Box.h,
//           Convex.h, Triangle.h (support functions)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the support interface GJK/EPA need, as one tagged struct instead of the
// implicit-object class tree. A shape is a convex "core" plus a spherical margin.
#ifndef AGES_PHYS_CORE_SUPPORT_HPP
#define AGES_PHYS_CORE_SUPPORT_HPP

#include "../convex/convex_data.hpp"
#include "ages/phys/geometry.hpp"

namespace ages {
namespace phys {
namespace core {

enum class SupportKind : uint8_t { Point, Segment, Box, Convex, Triangle };

struct SupportShape {
    SupportKind kind = SupportKind::Point;
    Real margin = 0;
    Vec3 p0, p1, p2;             // point; segment ends; box min/max; triangle corners
    const ConvexData* convex = nullptr;
    Vec3 scale{1, 1, 1};         // convex only (primitives have it folded in)

    // The core point furthest along dir (margin excluded). vertex is a stable id.
    Vec3 support_core(const Vec3& dir, int32_t& vertex) const;
    // Core plus margin and thickness along dir.
    Vec3 support(const Vec3& dir, Real thickness, int32_t& vertex) const;
    Vec3 center() const;
    // A margin-adjusted, scaled convex vertex.
    Vec3 convex_vertex(uint32_t i) const;
};

// False for TriangleMesh and HeightField (they are not convex).
bool make_support_shape(const GeomRef& g, SupportShape& out);
SupportShape make_triangle_shape(const Vec3& a, const Vec3& b, const Vec3& c);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
