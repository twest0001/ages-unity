// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/CollisionConvexMesh.h (FConvexBuilder)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_HULL_HPP
#define AGES_PHYS_CORE_HULL_HPP

#include "ages/ages_abi.h"
#include "ages/core/array.hpp"
#include "convex_data.hpp"

namespace ages {
namespace phys {
namespace core {

struct Hull {
    ages::Array<Vec3f> vertices;           // <= 255
    ages::Array<ConvexPlane> planes;
    ages::Array<ConvexFace> faces;
    ages::Array<uint8_t> indices;          // counter-clockwise about the face normal
    ages::Array<uint8_t> vertex_planes;    // 3 per vertex
    ages::Array<Vec3f> triangle_corners;   // the unmerged triangle hull, 3 per triangle
    explicit Hull(Host host)
        : vertices(host), planes(host), faces(host), indices(host), vertex_planes(host),
          triangle_corners(host)
    {
    }
};

// Convex hull of the points with near-coplanar faces merged. merge_distance is the
// furthest a merged face's vertices may lie from its plane (cm).
// AGES_ERR_INVALID_ARG for point sets with no volume (colinear or coincident).
ages_result build_hull(Host host, const Vec3f* points, uint32_t count, Real merge_distance, Hull& out);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
