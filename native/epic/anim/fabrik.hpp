// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Private/FABRIK.cpp, Public/FABRIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_ANIM_FABRIK_HPP
#define AGES_EPIC_ANIM_FABRIK_HPP

#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {
namespace ik {

// positions[0] is the fixed root; lengths[i] is the length of the segment from
// positions[i - 1] to positions[i] (lengths[0] unused). Returns true if anything moved.
inline bool solve_fabrik(ages_vec3* positions, const float* lengths, uint32_t count, ages_vec3 target,
                         float maximum_reach, float precision, int32_t max_iterations)
{
    if (count < 2) return false;
    const auto toward = [](ages_vec3 from, ages_vec3 to, float length) {
        return from + dmath::normalize(to - from) * length;
    };

    if (dmath::distance_sq(positions[0], target) > maximum_reach * maximum_reach) {
        for (uint32_t i = 1; i < count; ++i) positions[i] = toward(positions[i - 1], target, lengths[i]);
        return true;
    }

    const uint32_t tip = count - 1;
    float slop = dmath::distance(positions[tip], target);
    if (!(slop > precision)) return false;

    positions[tip] = target;
    int32_t iteration = 0;
    while (slop > precision && iteration++ < max_iterations) {
        for (uint32_t i = tip - 1; i > 0; --i) positions[i] = toward(positions[i + 1], positions[i], lengths[i + 1]);
        for (uint32_t i = 1; i < tip; ++i) positions[i] = toward(positions[i - 1], positions[i], lengths[i]);
        slop = absf(lengths[tip] - dmath::distance(positions[tip - 1], target));
    }
    positions[tip] = toward(positions[tip - 1], positions[tip], lengths[tip]);
    return true;
}

}  // namespace ik
}  // namespace anim
}  // namespace ages

#endif
