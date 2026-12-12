// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. A camera centred grid listing the cards over each cell, so that
// ray hits can find the surface cache. Clear, then build (dispatch over cards).
#ifndef AGES_GI_CARD_GRID_HLSL
#define AGES_GI_CARD_GRID_HLSL

#include "AgesGiGpu.hlsl"

StructuredBuffer<AgesGiCard> _AgesGiCards;
RWStructuredBuffer<uint> _AgesGiCardGridOut;

[numthreads(64, 1, 1)]
void AgesGiClearCardGrid(uint3 id : SV_DispatchThreadID)
{
    uint3 dims = (uint3)_AgesGiCardGridDims.xyz;
    if (id.x < dims.x * dims.y * dims.z) _AgesGiCardGridOut[id.x * (AGES_GI_CARDS_PER_CELL + 1)] = 0;
}

[numthreads(64, 1, 1)]
void AgesGiBuildCardGrid(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)_AgesGiCardGridDims.w) return;
    AgesGiCard card = _AgesGiCards[id.x];
    if (!(card.flags & AGES_GI_CARD_VALID) || !(card.flags & AGES_GI_CARD_CAPTURED)) return;

    int3 dims = (int3)_AgesGiCardGridDims.xyz;
    float3 extent = abs(card.axisX) + abs(card.axisY) + abs(card.axisZ);
    int3 lo = (int3)floor((card.center - extent - _AgesGiCardGridOrigin.xyz) / _AgesGiCardGridOrigin.w);
    int3 hi = (int3)floor((card.center + extent - _AgesGiCardGridOrigin.xyz) / _AgesGiCardGridOrigin.w);
    lo = max(lo, 0);
    hi = min(hi, dims - 1);
    hi = min(hi, lo + 15); // bounds the work of very large cards

    [loop] for (int z = lo.z; z <= hi.z; z++)
        [loop] for (int y = lo.y; y <= hi.y; y++)
            [loop] for (int x = lo.x; x <= hi.x; x++)
            {
                uint base = (uint)(x + dims.x * (y + dims.y * z)) * (AGES_GI_CARDS_PER_CELL + 1);
                uint slot;
                InterlockedAdd(_AgesGiCardGridOut[base], 1, slot);
                if (slot < AGES_GI_CARDS_PER_CELL) _AgesGiCardGridOut[base + 1 + slot] = id.x;
            }
}

#endif // AGES_GI_CARD_GRID_HLSL
