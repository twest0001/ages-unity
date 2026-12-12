// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDJointConstraints.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// FPBDJointSettings::Sanitize.

#include "ages/phys/joint_settings.hpp"

namespace ages {
namespace phys {

void JointSettings::sanitize()
{
    constexpr int Twist = int(JointAngularConstraintIndex::Twist);
    constexpr int Swing1 = int(JointAngularConstraintIndex::Swing1);
    constexpr int Swing2 = int(JointAngularConstraintIndex::Swing2);

    // Disable soft joints for locked dofs
    if ((linear_motion_types[0] == JointMotionType::Locked) && (linear_motion_types[1] == JointMotionType::Locked) &&
        (linear_motion_types[2] == JointMotionType::Locked)) {
        soft_linear_limits_enabled = false;
    }
    if (angular_motion_types[Twist] == JointMotionType::Locked) soft_twist_limits_enabled = false;
    if ((angular_motion_types[Swing1] == JointMotionType::Locked) &&
        (angular_motion_types[Swing2] == JointMotionType::Locked)) {
        soft_swing_limits_enabled = false;
    }

    // Reset limits if they won't be used (means we don't have to check if limited/locked in a few cases).
    // A side effect: if we enable a constraint, we need to reset the value of the limit.
    if ((linear_motion_types[0] != JointMotionType::Limited) && (linear_motion_types[1] != JointMotionType::Limited) &&
        (linear_motion_types[2] != JointMotionType::Limited)) {
        linear_limit = 0;
    }
    if (angular_motion_types[Twist] != JointMotionType::Limited) angular_limits[Twist] = 0;
    if (angular_motion_types[Swing1] != JointMotionType::Limited) angular_limits[Swing1] = 0;
    if (angular_motion_types[Swing2] != JointMotionType::Limited) angular_limits[Swing2] = 0;

    // If we have a zero degree limit angle, lock the joint, or set a non-zero limit (to avoid division by zero in
    // axis calculations)
    const Real MinAngularLimit = Real(0.01f);
    const int Axes[3] = {Twist, Swing1, Swing2};
    for (const int Axis : Axes) {
        const bool bSoft = Axis == Twist ? soft_twist_limits_enabled : soft_swing_limits_enabled;
        if ((angular_motion_types[Axis] == JointMotionType::Limited) && (angular_limits[Axis] < MinAngularLimit)) {
            if (bSoft) {
                angular_limits[Axis] = MinAngularLimit;
            } else {
                angular_motion_types[Axis] = JointMotionType::Locked;
            }
        }
    }

    // SLerp drive is only allowed if no angular dofs are locked
    if (angular_slerp_position_drive_enabled || angular_slerp_velocity_drive_enabled) {
        if ((angular_motion_types[Twist] == JointMotionType::Locked) ||
            (angular_motion_types[Swing1] == JointMotionType::Locked) ||
            (angular_motion_types[Swing2] == JointMotionType::Locked)) {
            angular_slerp_position_drive_enabled = false;
            angular_slerp_velocity_drive_enabled = false;
        }
    }
}

}  // namespace phys
}  // namespace ages
