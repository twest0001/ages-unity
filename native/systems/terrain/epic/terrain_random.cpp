// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/RandomStream.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_terrain_epic.h"

void ages_terrain_epic_random_init(ages_terrain_epic_random* r, int32_t seed)
{
    r->seed = uint32_t(seed);
}

uint32_t ages_terrain_epic_random_uint(ages_terrain_epic_random* r)
{
    r->seed = r->seed * 196314165u + 907633515u;
    return r->seed;
}

float ages_terrain_epic_random_fraction(ages_terrain_epic_random* r)
{
    union { uint32_t u; float f; } bits = {0x3F800000u | (ages_terrain_epic_random_uint(r) >> 9)};
    return bits.f - 1.0f;
}
