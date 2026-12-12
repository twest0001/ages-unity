// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/TriangleMeshImplicitObject.h, HeightField.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the triangle visitors of FTriangleMeshImplicitObject and FHeightField behind
// one interface, so queries and contact generation are written once.
#ifndef AGES_PHYS_CORE_TRIANGLE_SOURCE_HPP
#define AGES_PHYS_CORE_TRIANGLE_SOURCE_HPP

#include "ages/phys/geometry.hpp"

namespace ages {
namespace phys {
namespace core {

struct Triangle {
    Vec3 v[3];                 // shape-local, scaled; front face = cross(b - a, c - a)
    Vec3 neighbour_normal[3];  // face normal across edge i (v[i] -> v[i+1])
    uint8_t has_neighbour;     // bit i
    uint8_t convex_edges;      // bit i: the surface bends away across edge i
    int32_t face_index;
};

// Return false to stop.
using TriangleVisit = bool (*)(void* user, int32_t face_index);
// Return false to stop; shorten *length to clip the ray.
using TriangleRayVisit = bool (*)(void* user, int32_t face_index, Real* length);

struct TriangleSource {
    const GeomRef* geom = nullptr;
    Vec3 scale{1, 1, 1};

    AABB3 bounds() const;                                    // shape-local, scaled
    bool triangle(int32_t face_index, Triangle& out) const;  // false: bad index or a hole
    // Every triangle whose bounds overlap box (shape-local, scaled).
    void overlap(const AABB3& box, void* user, TriangleVisit visit) const;
    // Every triangle the ray, inflated by half_extents, may touch.
    void raycast(const Vec3& start, const Vec3& dir, Real length, const Vec3& half_extents, void* user,
                 TriangleRayVisit visit) const;
};

bool make_triangle_source(const GeomRef& g, TriangleSource& out);
inline bool is_triangle_geom(GeomType t) { return t == GeomType::TriangleMesh || t == GeomType::HeightField; }

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
