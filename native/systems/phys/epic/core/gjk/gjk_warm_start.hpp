// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/GJK.h (TGJKSimplexData)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The persistent simplex of a shape pair, stored per collision constraint by the
// solver. Plain data (it may be saved in state); all zero means cold.
#ifndef AGES_PHYS_CORE_GJK_WARM_START_HPP
#define AGES_PHYS_CORE_GJK_WARM_START_HPP

#include "ages/phys/geometry.hpp"

namespace ages {
namespace phys {

struct GjkWarmStart {
    Vec3 as[4];        // support points on A, in A's space
    Vec3 bs[4];        // support points on B, in B's space
    Real barycentric[4];
    int32_t num_verts; // 0 = cold
    int32_t _pad0;
};

}  // namespace phys
}  // namespace ages

#endif
