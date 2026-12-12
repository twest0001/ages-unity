// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp (MirrorPose, MirrorVector, MirrorQuat),
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchMirrorDataCache.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_MOTION_EPIC_MM_MIRROR_HPP
#define AGES_MOTION_EPIC_MM_MIRROR_HPP

#include <stdint.h>

#include "ages/animcore/transform.hpp"

namespace ages {
namespace motion {
namespace mm {

struct Mirror {
    ages_vec3 normal;            // unit, model space
    const int32_t* partners;     // [bone_count], partners[partners[i]] == i
    const int32_t* parents;      // [bone_count]
    const ages_quat* ref;        // [bone_count] model-space reference rotations
    uint32_t bone_count;
};

// Mirrors a LOCAL pose in place.
void mirror_pose(const Mirror& m, ages_transform* local);

// Mirrors a root transform (root motion).
anim::Transform mirror_root(const Mirror& m, const anim::Transform& t);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
