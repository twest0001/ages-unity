// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapStats.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Statistic counters, always on (the buffer is small). The adapter's kernels
// bind _AgesVsmStats.
#ifndef AGES_VSM_STATS_HLSL
#define AGES_VSM_STATS_HLSL

#include "AgesVsmWaveOps.hlsl"

AGES_VSM_RWBUFFER(uint, _AgesVsmStats);

void AgesVsmStatsAdd(uint index, uint value)
{
    InterlockedAdd(_AgesVsmStats[index], value);
}

void AgesVsmStatsInc(uint index)
{
    AGES_VSM_WAVE_ADD(_AgesVsmStats[index], 1u);
}

#endif // AGES_VSM_STATS_HLSL
