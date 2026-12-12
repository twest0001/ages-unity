// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/sched/priority.hpp"

namespace ages {
namespace pcg {

float priority_distance_direction(double distance_cells, int has_direction, double dot)
{
    constexpr double kDirectionWeight = 1.0;
    if (!(distance_cells > 1.0e-4)) return 1.0f;  // inside the cell
    double priority = 1.0 / (distance_cells > 1.0 ? distance_cells : 1.0);
    double max_priority = 1.0;
    if (has_direction) {
        priority += kDirectionWeight * (0.5 + 0.5 * dot);  // lerp(0.5, 1, dot)
        max_priority += kDirectionWeight;
    }
    return static_cast<float>(priority / max_priority);
}

}  // namespace pcg
}  // namespace ages
