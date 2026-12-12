// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/Navigation/PathFollowingComponent.cpp
//   (HasReachedInternal, HasReachedCurrentTarget, IsBlocked)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The rules path following decides by. Changes from the original: plain values
// instead of the movement interface; the up axis is a parameter; custom link
// reach conditions are left out. NOT YET COMPILED OR TESTED.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_nav_epic.h"

using namespace ages::dmath;

extern "C" uint32_t ages_nav_epic_has_reached(const ages_vec3* up, const ages_vec3* goal, const ages_vec3* position,
                                              float threshold, float agent_radius, float radius_multiplier,
                                              float half_height)
{
    const ages_vec3 to_goal = sub(*goal, *position);
    const float height = dot(to_goal, *up);
    const float use_radius = threshold + agent_radius * radius_multiplier;
    if (length_sq(sub(to_goal, scale(*up, height))) > use_radius * use_radius) return 0u;
    const float use_height = half_height * AGES_NAV_EPIC_HALF_HEIGHT_PCT;
    return (height <= use_height && height >= -use_height) ? 1u : 0u;
}

extern "C" uint32_t ages_nav_epic_target_reached(const ages_vec3* up, const ages_vec3* target,
                                                 const ages_vec3* direction, const ages_vec3* position,
                                                 float threshold, float agent_radius, float half_height)
{
    // Moved too far.
    if (dot(sub(*target, *position), *direction) < 0.0f) return 1u;
    // Or standing at the target: exact, for moving near corners.
    return ages_nav_epic_has_reached(up, target, position, threshold, agent_radius, AGES_NAV_EPIC_CORNER_RADIUS_PCT,
                                     half_height);
}

extern "C" uint32_t ages_nav_epic_is_blocked(const ages_vec3* samples, uint32_t count, float distance)
{
    if (count == 0) return 0u;
    ages_vec3 centre = {0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < count; ++i) centre = add(centre, samples[i]);
    centre = scale(centre, 1.0f / float(count));
    for (uint32_t i = 0; i < count; ++i)
        if (distance_sq(samples[i], centre) > distance * distance) return 0u;
    return 1u;
}
