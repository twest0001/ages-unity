// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsVisibleLightHash.usf, MegaLightsFilterVisibleLightHash.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// UpdateLightHash: one group per 8x8 screen tile, records which of the tile's
// samples were visible or hidden. Runs after tracing.
// FilterLightHash: one thread per tile, merges the four neighbours.
#ifndef AGES_ML_LIGHT_HISTORY_HLSL
#define AGES_ML_LIGHT_HISTORY_HLSL

#include "AgesMLSampleCommon.hlsl"
#include "AgesMLLightHash.hlsl"

Texture2D<uint> _AgesMLSamples;
RWStructuredBuffer<uint> _AgesMLVisibleHash;
RWStructuredBuffer<uint> _AgesMLHiddenHash;
StructuredBuffer<uint> _AgesMLVisibleHashIn;
StructuredBuffer<uint> _AgesMLHiddenHashIn;
RWStructuredBuffer<uint> _AgesMLVisibleHashFiltered;
RWStructuredBuffer<uint> _AgesMLHiddenHashFiltered;

groupshared uint AgesMLSharedVisible[AGES_ML_VISIBLE_WORDS];
groupshared uint AgesMLSharedHidden[AGES_ML_HIDDEN_WORDS];

// Dispatch (AgesML_Hash.x, AgesML_Hash.y, 1) groups.
[numthreads(8, 8, 1)]
void UpdateLightHash(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, uint threadIndex : SV_GroupIndex)
{
    if (threadIndex < AGES_ML_VISIBLE_WORDS) AgesMLSharedVisible[threadIndex] = 0;
    if (threadIndex < AGES_ML_HIDDEN_WORDS) AgesMLSharedHidden[threadIndex] = 0;
    GroupMemoryBarrierWithGroupSync();

    uint2 tile = groupId.xy;
    uint2 tileSize = (AGES_ML_HASH_TILE_SIZE / AgesML_SampleLayout.xy) * AgesML_SampleLayout.zw;
    uint2 sampleViewSize = uint2(AgesML_DownsampledSize.xy) * AgesML_SampleLayout.zw;
    uint2 rectMin = tile * tileSize;
    uint2 rectMax = min(rectMin + tileSize, sampleViewSize);
    uint2 perThread = (tileSize + 7u) / 8u;

    uint visible[AGES_ML_VISIBLE_WORDS] = { 0, 0, 0, 0 };
    uint hidden[AGES_ML_HIDDEN_WORDS] = { 0, 0 };

    [loop]
    for (uint y = 0; y < perThread.y; ++y)
    {
        [loop]
        for (uint x = 0; x < perThread.x; ++x)
        {
            uint2 coord = rectMin + threadId.xy * perThread + uint2(x, y);
            if (any(coord >= rectMax)) continue;
            AgesMLSample s = AgesMLUnpackSample(_AgesMLSamples[coord]);
            if (s.lightIndex == AGES_ML_NO_LIGHT || s.weight <= 0.0) continue;
            if (s.visible) AgesMLMarkVisibleLight(visible, s.lightIndex);
            else AgesMLMarkHiddenLight(hidden, s.lightIndex);
        }
    }

    for (uint w = 0; w < AGES_ML_VISIBLE_WORDS; ++w) InterlockedOr(AgesMLSharedVisible[w], visible[w]);
    for (uint h = 0; h < AGES_ML_HIDDEN_WORDS; ++h) InterlockedOr(AgesMLSharedHidden[h], hidden[h]);
    GroupMemoryBarrierWithGroupSync();

    uint tileIndex = tile.y * AgesML_Hash.x + tile.x;
    if (threadIndex < AGES_ML_VISIBLE_WORDS)
    {
        _AgesMLVisibleHash[tileIndex * AGES_ML_VISIBLE_WORDS + threadIndex] = AgesMLSharedVisible[threadIndex];
    }
    if (threadIndex < AGES_ML_HIDDEN_WORDS)
    {
        _AgesMLHiddenHash[tileIndex * AGES_ML_HIDDEN_WORDS + threadIndex] = AgesMLSharedHidden[threadIndex];
    }
}

// Dispatch ceil(AgesML_Hash.xy / 8) groups.
[numthreads(8, 8, 1)]
void FilterLightHash(uint3 dispatchId : SV_DispatchThreadID)
{
    int2 tile = int2(dispatchId.xy);
    int2 tiles = int2(AgesML_Hash.xy);
    if (any(tile >= tiles)) return;

    uint visible[AGES_ML_VISIBLE_WORDS] = { 0, 0, 0, 0 };
    uint hidden[AGES_ML_HIDDEN_WORDS] = { 0, 0 };
    const int2 offsets[5] = { int2(0, 0), int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };

    for (uint n = 0; n < 5; ++n)
    {
        int2 t = tile + offsets[n];
        if (any(t < 0) || any(t >= tiles)) continue;
        uint index = uint(t.y * tiles.x + t.x);
        for (uint w = 0; w < AGES_ML_VISIBLE_WORDS; ++w) visible[w] |= _AgesMLVisibleHashIn[index * AGES_ML_VISIBLE_WORDS + w];
        for (uint h = 0; h < AGES_ML_HIDDEN_WORDS; ++h) hidden[h] |= _AgesMLHiddenHashIn[index * AGES_ML_HIDDEN_WORDS + h];
    }

    uint tileIndex = uint(tile.y * tiles.x + tile.x);
    for (uint w = 0; w < AGES_ML_VISIBLE_WORDS; ++w) _AgesMLVisibleHashFiltered[tileIndex * AGES_ML_VISIBLE_WORDS + w] = visible[w];
    for (uint h = 0; h < AGES_ML_HIDDEN_WORDS; ++h) _AgesMLHiddenHashFiltered[tileIndex * AGES_ML_HIDDEN_WORDS + h] = hidden[h];
}

#endif
