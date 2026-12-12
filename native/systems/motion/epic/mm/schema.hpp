// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchSchema.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Trajectory,Pose,Group,Padding,Position,Velocity,Heading,Phase,Curve,Distance,FilterCrashingLegs}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A schema descriptor becomes a flat list of leaf channels with fixed places in
// the feature vector.
#ifndef AGES_MOTION_EPIC_MM_SCHEMA_HPP
#define AGES_MOTION_EPIC_MM_SCHEMA_HPP

#include <stdint.h>

#include "../../src/mm_blob.hpp"
#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/space.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace motion {
namespace mm {

// Appends the leaf channels of `desc` and returns the vector size in *dims.
ages_result flatten_channels(const ages_mm_schema_desc& desc, const anim::SkeletonView& skeleton,
                             const anim::Space& space, Array<Channel>* out, uint32_t* dims);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
