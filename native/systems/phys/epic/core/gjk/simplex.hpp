// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Simplex.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_SIMPLEX_HPP
#define AGES_PHYS_CORE_SIMPLEX_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {
namespace core {

struct Simplex {
    int32_t num = 0;
    Vec3 w[4];   // a - b
    Vec3 a[4];
    Vec3 b[4];
    Real bary[4] = {0, 0, 0, 0};
};

// Returns the point of the simplex closest to the origin and reduces the simplex to
// the sub-simplex that contains it (barycentric weights in bary).
// SimplexFindClosestToOrigin.
Vec3 simplex_closest_to_origin(Simplex& s);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
