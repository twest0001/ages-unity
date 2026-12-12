// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_OrientationWarping.cpp,
//           Engine/Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_StrideWarping.cpp,
//           Engine/Source/Runtime/AnimGraphRuntime/Private/BoneControllers/BoneControllerSolvers.cpp,
//           Engine/Source/Runtime/Engine/Classes/Engine/SpringInterpolator.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Orientation and stride warping of one pose. Bones are changed in model space
// and written back as local transforms.
#ifndef AGES_MOTION_EPIC_POSE_WARP_HPP
#define AGES_MOTION_EPIC_POSE_WARP_HPP

#include <stdint.h>

#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include "ages/animcore/space.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace motion {
namespace posewarp {

constexpr uint32_t kMaxSpine = 16, kMaxLegs = 8, kMaxIkFeet = 8;

struct Settings {
    uint32_t bone_count;
    uint32_t features;  // AGES_POSE_WARP_*
    int32_t root_bone;
    // orientation
    int32_t spine[kMaxSpine];  // parents before children
    float spine_weight[kMaxSpine];
    uint32_t spine_count;
    float distributed_alpha;
    int32_t ik_feet[kMaxIkFeet];
    uint32_t ik_foot_count;
    int32_t ik_foot_root;  // -1: the IK feet hang off the root
    float rotation_interp_speed, counter_interp_speed;
    float max_correction, max_compensate;
    float min_root_speed;  // host units/s
    float locomotion_threshold;
    uint32_t orientation_flags;
    // stride
    ages_stride_leg legs[kMaxLegs];
    uint32_t leg_count;
    int32_t pelvis;
    float scale_min, scale_max;
    uint32_t stride_flags;
};

// Plain data (saved as is).
struct State {
    uint32_t updated;  // 0 until the first frame
    float angle;       // the orientation correction in effect
    float counter_target;
    ages_vec3 root_direction;
    ages_vec3 stride_direction;
    // The pelvis spring.
    ages_vec3 spring_position, spring_velocity;
    float spring_time;
    uint32_t spring_moving;
};

// Shares the spine counter-rotation between the listed bones.
void spine_weights(const int32_t* parents, Settings& s);

// Warps the LOCAL pose and, in graph mode, the root motion (may be null).
// `model` is scratch for bone_count transforms.
void evaluate(const Settings& s, State& state, const anim::Space& space, const int32_t* parents,
              const ages_pose_warp_input& in, float dt, ages_transform* pose, ages_transform* root_motion,
              ages_transform* model);

}  // namespace posewarp
}  // namespace motion
}  // namespace ages

#endif
