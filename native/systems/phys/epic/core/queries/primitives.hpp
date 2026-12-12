// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosCore/Public/Chaos/Raycasts.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_QUERY_PRIMITIVES_HPP
#define AGES_PHYS_CORE_QUERY_PRIMITIVES_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {
namespace core {

// dir is unit length. time 0 means the start is inside. Normals are only written
// for time > 0.
bool ray_sphere(const Vec3& center, Real radius, const Vec3& start, const Vec3& dir, Real length, Real& out_time,
                Vec3& out_normal);
bool ray_capsule(const Vec3& x0, const Vec3& x1, Real radius, const Vec3& start, const Vec3& dir, Real length,
                 Real& out_time, Vec3& out_normal);
bool ray_box(const Vec3& min, const Vec3& max, const Vec3& start, const Vec3& dir, Real length, Real& out_time,
             Vec3& out_normal);
Vec3 closest_point_on_segment(const Vec3& a, const Vec3& b, const Vec3& p);
Vec3 closest_point_on_triangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& p);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
