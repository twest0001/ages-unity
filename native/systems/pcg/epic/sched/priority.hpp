// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cell generation priority by distance and view direction.
#ifndef AGES_PCG_EPIC_PRIORITY_HPP
#define AGES_PCG_EPIC_PRIORITY_HPP

namespace ages {
namespace pcg {

// In [0, 1], larger first. `distance_cells` is the distance from the source to
// the nearest point of the cell in cell widths (0 inside it); `dot` is the cosine
// between the view direction and the direction to the cell.
float priority_distance_direction(double distance_cells, int has_direction, double dot);

}  // namespace pcg
}  // namespace ages

#endif
