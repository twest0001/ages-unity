// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Private/SoftIK.cpp, Public/SoftIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_IK_EPIC_SOFT_IK_HPP
#define AGES_IK_EPIC_SOFT_IK_HPP

#include "ages/animcore/math.hpp"

namespace ages {
namespace ik {

// Eases an effector that reaches toward the end of the chain's length, so a limb
// does not snap straight. SoftLengthPercent 1 = off. `alpha` blends the softness.
inline void soften_effector_position(ages_vec3 root, float total_length, float soft_length_percent, float alpha,
                                     ages_vec3* in_out_effector)
{
    using namespace anim;
    constexpr float kKinda = 1e-4f;
    if (absf(1.0f - soft_length_percent) < kKinda) return;  // soft length near zero
    if (total_length <= kKinda) return;                      // chain length near zero

    ages_vec3 start_to_effector = *in_out_effector - root;
    const float current_length = dmath::length(start_to_effector);
    if (current_length > kSmall) start_to_effector = start_to_effector * (1.0f / current_length);

    const float soft_distance = total_length * (1.0f - minf(1.0f, soft_length_percent));
    const float hard_length = total_length - soft_distance;
    const float current_delta = current_length - hard_length;
    if (current_delta <= kKinda || soft_distance <= kKinda) return;  // not in the soft zone

    const float percent_into_soft = current_delta / soft_distance;
    const float softened_length = hard_length + soft_distance * (1.0f - det_exp(-percent_into_soft));

    const float final_alpha = clampf(alpha, 0.0f, 1.0f);
    if (final_alpha < 1.0f) {
        const float max_length = minf(current_length, total_length);
        *in_out_effector = root + start_to_effector * lerpf(max_length, softened_length, alpha);
    } else {
        *in_out_effector = root + start_to_effector * softened_length;
    }
}

}  // namespace ik
}  // namespace ages

#endif
