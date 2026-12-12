// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HLSL twin of the GPU records in native/systems/gi/include/ages/ages_gi.h.
// Change both together. Engine-neutral: structures and pure functions only;
// buffers are declared by the pass adapters.
#ifndef AGES_GI_RECORDS_HLSL
#define AGES_GI_RECORDS_HLSL

#define AGES_GI_PAGE_SIZE 128
#define AGES_GI_INVALID_INDEX 0xFFFFFFFFu

#define AGES_GI_CARD_VALID 1u
#define AGES_GI_CARD_CAPTURED 2u
#define AGES_GI_CARD_TWO_SIDED 4u

#define AGES_GI_CAPTURE_NEW 1u   // capture request flags: also clear the lighting history

#define AGES_GI_PROBE_VALID 1u
#define AGES_GI_PROBE_TRACED 2u
#define AGES_GI_PROBE_LEVEL_SHIFT 8u

// 64 bytes
struct AgesGiCard
{
    float3 center;       // camera-relative
    uint atlasXY;        // x | y << 16
    float3 axisX;        // half-extent vectors of the oriented box
    uint atlasSize;      // width | height << 16
    float3 axisY;
    uint flags;
    float3 axisZ;        // half depth, pointing out of the card
    uint instanceSlot;
};

// 32 bytes
struct AgesGiClipmap
{
    float3 origin;       // camera-relative minimum corner
    float cellSize;
    uint3 base;          // ring offset
    uint resolution;
};

// 16 bytes
struct AgesGiProbe
{
    float3 position;     // camera-relative
    uint flags;          // AGES_GI_PROBE_* | level << AGES_GI_PROBE_LEVEL_SHIFT
};

uint2 AgesGiCardAtlasXY(AgesGiCard card) { return uint2(card.atlasXY & 0xFFFFu, card.atlasXY >> 16); }
uint2 AgesGiCardAtlasSize(AgesGiCard card) { return uint2(card.atlasSize & 0xFFFFu, card.atlasSize >> 16); }

// uv in [0,1]^2 and depth in [0,1] (0 at +axisZ) to a camera-relative position.
float3 AgesGiCardPosition(AgesGiCard card, float2 uv, float depth)
{
    return card.center + card.axisX * (uv.x * 2.0 - 1.0) + card.axisY * (uv.y * 2.0 - 1.0)
        + card.axisZ * (1.0 - depth * 2.0);
}

// Inverse of AgesGiCardPosition: returns (u, v, depth). Axes are orthogonal.
float3 AgesGiCardProject(AgesGiCard card, float3 position)
{
    float3 d = position - card.center;
    float x = dot(d, card.axisX) / max(dot(card.axisX, card.axisX), 1e-12);
    float y = dot(d, card.axisY) / max(dot(card.axisY, card.axisY), 1e-12);
    float z = dot(d, card.axisZ) / max(dot(card.axisZ, card.axisZ), 1e-12);
    return float3(x * 0.5 + 0.5, y * 0.5 + 0.5, 0.5 - z * 0.5);
}

// Local cell of a camera-relative position; false outside the grid.
bool AgesGiClipmapCell(AgesGiClipmap clipmap, float3 position, out int3 cell)
{
    cell = int3(floor((position - clipmap.origin) / clipmap.cellSize));
    return all(cell >= 0) && all(cell < int(clipmap.resolution));
}

// Index into the indirection buffer for a local cell of clipmap `level`.
uint AgesGiIndirectionIndex(AgesGiClipmap clipmap, uint level, int3 cell)
{
    uint r = clipmap.resolution;
    uint3 t = (clipmap.base + uint3(cell)) % r;
    return level * r * r * r + t.x + r * (t.y + r * t.z);
}

#endif
