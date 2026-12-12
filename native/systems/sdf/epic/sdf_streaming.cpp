// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/DistanceFieldStreaming.usf (ComputeDistanceFieldAssetWantedMipsCS);
//           Engine/Source/Runtime/Renderer/Private/DistanceFieldStreaming.cpp (the two camera-centred boxes)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_sdf_epic.h"

namespace {

bool overlaps(const float camera[3], float half_extent, const float center[3], const float extent[3])
{
    for (int a = 0; a < 3; ++a)
        if (__builtin_fabsf(center[a] - camera[a]) - (half_extent + extent[a]) > 0.0f) return false;
    return true;
}

}  // namespace

extern "C" uint32_t ages_sdf_epic_wanted_mips(const float camera[3], float inner_half_extent, float outer_half_extent,
                                              const float bounds_center[3], const float bounds_extent[3])
{
    if (!overlaps(camera, outer_half_extent, bounds_center, bounds_extent)) return 1u;
    return overlaps(camera, inner_half_extent, bounds_center, bounds_extent) ? 3u : 2u;
}
