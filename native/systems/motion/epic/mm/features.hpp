// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Position,Velocity,Heading,Trajectory,Pose,Curve,Distance,FilterCrashingLegs}.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureVectorHelper.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetIndexer.cpp (sample position/rotation/velocity)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The value of one feature channel, computed from any source of poses: a clip
// while a database is built, the character's history at run time.
#ifndef AGES_MOTION_EPIC_MM_FEATURES_HPP
#define AGES_MOTION_EPIC_MM_FEATURES_HPP

#include <stdint.h>

#include "../../src/mm_blob.hpp"
#include "ages/animcore/space.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace motion {
namespace mm {

constexpr float kFiniteDelta = 1.0f / 60.0f;  // s, for derivatives

// Times are seconds relative to the pose being described.
struct FeatureSampler {
    void* user;
    // Transform of `bone` (AGES_ANIM_NO_BONE: the root) in a space shared by all
    // times, so that root motion is visible.
    anim::Transform (*bone)(void* user, float time, int32_t bone);
    float (*curve)(void* user, float time, uint32_t name_id);
    // Sine and cosine of the foot phase, scaled by its certainty.
    void (*phase)(void* user, float time, int32_t bone, float* out2);
    // Root path length from `time` to the next event `name_id` (0 if none).
    float (*event_distance)(void* user, float time, uint32_t name_id);
};

// Writes channel.cardinality values.
void extract_feature(const Channel& channel, const anim::Space& space, const FeatureSampler& sampler,
                     float* out);

// Writes the (right, up, forward) components of `v`, stripped and optionally
// normalized.
void encode_vector(float* out, ages_vec3 v, const anim::Space& space, int32_t stripping, bool normalize);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
