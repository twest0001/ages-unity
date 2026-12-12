// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Sphere.h, Capsule.h, TaperedCapsule.h,
//   TaperedCylinder.h, Box.h, Convex.h, ImplicitObject.h, ImplicitObjectUnion.h;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationCollider.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shape constructors, the convex face tables and the segment-surface intersection
// (CCD) used inside epic/collision. phi_with_normal and shape_bounds are declared
// in ages/cloth/colliders.hpp.
#ifndef AGES_CLOTH_SHAPES_HPP
#define AGES_CLOTH_SHAPES_HPP

#include "ages/cloth/colliders.hpp"

namespace ages {
namespace cloth {

constexpr int32_t kMaxShapePlanes = 64;    // AGES_CLOTH_MAX_CONVEX_PLANES
constexpr int32_t kMaxShapePoints = 256;   // AGES_CLOTH_MAX_CONVEX_POINTS

Shape make_sphere(const Vec3& center, Real radius);
Shape make_capsule(const Vec3& p0, const Vec3& p1, Real radius);
Shape make_tapered_capsule(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1, const Vec3& one_sided_normal);
Shape make_tapered_cylinder(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1);
Shape make_box(const Vec3& center, const Vec3& half_extents);
Shape make_union(int32_t first_child, int32_t child_count);
// 5.9 sphere connection (FClothingSimulationCollider::FLODData::Add): a sphere when
// the ends coincide, a capsule when the radii match, else a tapered capsule.
Shape make_sphere_connection(const Vec3& p0, const Vec3& p1, Real radius0, Real radius1, const Vec3& one_sided_normal);

// A convex shape's points pool layout: points[first_point, first_point + point_count)
// are the surface points, then one header per plane (offset from first_point, vertex
// count, 0), then each face's vertices in winding order. Writes the headers and face
// vertices after the points; returns the number of entries written, or -1 when
// `capacity` (entries after the points) is too small.
int32_t convex_build_faces(const Real* planes, int32_t plane_count, const Vec3* points, int32_t point_count,
                           Vec3* out_table, int32_t capacity);
// Upper bound of the entries convex_build_faces writes.
inline int32_t convex_face_table_bound(int32_t plane_count, int32_t point_count)
{
    // Euler: a convex polytope with V vertices has at most 6V - 12 face corners.
    const int32_t corners = point_count > 0 ? 6 * point_count : 0;
    return plane_count + corners;
}

// 5.9 FImplicitObject::FindClosestIntersection: the first point of the segment
// start -> end that comes within `thickness` of the surface.
bool find_closest_intersection(const Shape& shape, const ShapePools& pools, const Vec3& start, const Vec3& end,
                               Real thickness, Vec3& out_point);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_SHAPES_HPP
