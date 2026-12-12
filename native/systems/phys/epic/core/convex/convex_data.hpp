// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h, ConvexStructureData.h,
//           ConvexHalfEdgeStructureData.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: FConvex's planes, vertices and structure data as one pointer-free block
// inside a cooked blob. Offsets are relative to the start of ConvexData.
#ifndef AGES_PHYS_CORE_CONVEX_DATA_HPP
#define AGES_PHYS_CORE_CONVEX_DATA_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

struct ConvexPlane {   // dot(n, x) = d on the face, n outward
    Vec3f n;
    RealSingle d;
};
struct ConvexFace {
    uint16_t first;    // into the face index array
    uint16_t count;    // vertices, counter-clockwise about n (right-hand rule)
};

struct ConvexData {
    uint32_t vertex_count;       // <= 255
    uint32_t face_count;
    uint32_t face_index_count;
    uint32_t _pad0;
    Real margin;                 // cm, the cooked default
    Real volume;                 // cm^3
    Vec3 center_of_mass;
    Vec3 inertia;                // at density 1, diagonal in rotation_of_mass
    Rotation3 rotation_of_mass;
    AABB3 bounds;
    uint32_t vertices_offset;    // Vec3f[vertex_count]
    uint32_t planes_offset;      // ConvexPlane[face_count]
    uint32_t faces_offset;       // ConvexFace[face_count]
    uint32_t indices_offset;     // uint8_t[face_index_count]
    uint32_t vertex_planes_offset; // uint8_t[3 * vertex_count]: three faces meeting at each vertex
    uint32_t _pad1;

    const uint8_t* at(uint32_t offset) const { return reinterpret_cast<const uint8_t*>(this) + offset; }
    const Vec3f* vertices() const { return reinterpret_cast<const Vec3f*>(at(vertices_offset)); }
    const ConvexPlane* planes() const { return reinterpret_cast<const ConvexPlane*>(at(planes_offset)); }
    const ConvexFace* faces() const { return reinterpret_cast<const ConvexFace*>(at(faces_offset)); }
    const uint8_t* indices() const { return at(indices_offset); }
    const uint8_t* vertex_planes() const { return at(vertex_planes_offset); }
};

}  // namespace phys
}  // namespace ages

#endif
