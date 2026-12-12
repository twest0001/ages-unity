// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. World space rays: sphere tracing of nested distance field
// volumes and radiance lookup at the hit from the surface cache cards.
#ifndef AGES_GI_WORLD_TRACE_HLSL
#define AGES_GI_WORLD_TRACE_HLSL

#include "AgesGiGpu.hlsl"

// Signed distance in world units, finest volume first.
Texture3D<float> _AgesGiSdf0;
Texture3D<float> _AgesGiSdf1;
Texture3D<float> _AgesGiSdf2;
Texture3D<float> _AgesGiSdf3;

StructuredBuffer<AgesGiCard> _AgesGiCards;
StructuredBuffer<uint> _AgesGiCardGrid;   // per cell: count, then AGES_GI_CARDS_PER_CELL card ids
Texture2D<float> _AgesGiCardDepth;        // 0 at the near face of the card box, 1 empty
Texture2D<float4> _AgesGiCardRadiance;    // outgoing radiance

// uvw of p in volume `level`, true when p is at least one voxel inside it.
bool AgesGiSdfCoord(int level, float3 p, out float3 uvw)
{
    uvw = (p - _AgesGiSdfOriginInvExtent[level].xyz) * _AgesGiSdfOriginInvExtent[level].w;
    float margin = 1.0 / _AgesGiSdfInfo.y;
    return all(uvw > margin) && all(uvw < 1.0 - margin);
}

float AgesGiSdfSample(int level, float3 uvw)
{
    if (level == 0) return _AgesGiSdf0.SampleLevel(AgesGi_linear_clamp_sampler, uvw, 0);
    if (level == 1) return _AgesGiSdf1.SampleLevel(AgesGi_linear_clamp_sampler, uvw, 0);
    if (level == 2) return _AgesGiSdf2.SampleLevel(AgesGi_linear_clamp_sampler, uvw, 0);
    return _AgesGiSdf3.SampleLevel(AgesGi_linear_clamp_sampler, uvw, 0);
}

// Distance at p from the finest volume that holds it.
bool AgesGiDistance(float3 p, out float distance, out float voxel, out int level)
{
    int count = (int)_AgesGiSdfInfo.x;
    [loop] for (level = 0; level < count; level++)
    {
        float3 uvw;
        if (AgesGiSdfCoord(level, p, uvw))
        {
            distance = AgesGiSdfSample(level, uvw);
            voxel = 1.0 / (_AgesGiSdfOriginInvExtent[level].w * _AgesGiSdfInfo.y);
            return true;
        }
    }
    distance = 0;
    voxel = 0;
    return false;
}

bool AgesGiTraceDistanceField(float3 origin, float3 direction, float maxDistance, uint maxSteps, out float hitT)
{
    float t = 0;
    for (uint i = 0; i < maxSteps && t < maxDistance; i++)
    {
        float d, voxel; int level;
        if (!AgesGiDistance(origin + direction * t, d, voxel, level)) break;
        if (d < voxel * 0.5)
        {
            hitT = t;
            return true;
        }
        t += max(d, voxel * 0.5);
    }
    hitT = maxDistance;
    return false;
}

float3 AgesGiDistanceNormal(float3 p, float3 fallback)
{
    float d, voxel; int level;
    if (!AgesGiDistance(p, d, voxel, level)) return fallback;
    float3 uvw;
    AgesGiSdfCoord(level, p, uvw);
    float h = 1.0 / _AgesGiSdfInfo.y;
    float3 g = float3(
        AgesGiSdfSample(level, uvw + float3(h, 0, 0)) - AgesGiSdfSample(level, uvw - float3(h, 0, 0)),
        AgesGiSdfSample(level, uvw + float3(0, h, 0)) - AgesGiSdfSample(level, uvw - float3(0, h, 0)),
        AgesGiSdfSample(level, uvw + float3(0, 0, h)) - AgesGiSdfSample(level, uvw - float3(0, 0, h)));
    float len = length(g);
    return len > 1e-6 ? g / len : fallback;
}

uint2 AgesGiUnpack16(uint v) { return uint2(v & 0xffffu, v >> 16); }

// Outgoing radiance of the cards that cover a surface point. False when none do.
bool AgesGiSampleSurfaceCache(float3 p, float3 n, float thickness, out float3 radiance)
{
    radiance = 0;
    int3 dims = (int3)_AgesGiCardGridDims.xyz;
    int3 cell = (int3)floor((p - _AgesGiCardGridOrigin.xyz) / _AgesGiCardGridOrigin.w);
    if (any(cell < 0) || any(cell >= dims)) return false;

    uint base = (uint)(cell.x + dims.x * (cell.y + dims.y * cell.z)) * (AGES_GI_CARDS_PER_CELL + 1);
    uint count = min(_AgesGiCardGrid[base], (uint)AGES_GI_CARDS_PER_CELL);
    float total = 0;
    for (uint i = 0; i < count; i++)
    {
        AgesGiCard card = _AgesGiCards[_AgesGiCardGrid[base + 1 + i]];
        float halfDepth = length(card.axisZ);
        float3 normal = card.axisZ / max(halfDepth, 1e-6);
        float facing = dot(normal, n);
        if (card.flags & AGES_GI_CARD_TWO_SIDED) facing = abs(facing);
        if (facing <= 0.05) continue;
        float3 uvd = AgesGiCardProject(card, p);
        float height = (0.5 - uvd.z) * 2 * halfDepth;
        if (any(uvd.xy < 0) || any(uvd.xy > 1) || abs(height) > halfDepth + thickness) continue;

        float2 size = AgesGiCardAtlasSize(card);
        uint2 texel = AgesGiCardAtlasXY(card) + (uint2)min(uvd.xy * size, size - 1);
        float depth = _AgesGiCardDepth.Load(int3(texel, 0));
        if (depth >= 1) continue;
        float miss = abs(height - halfDepth * (1 - 2 * depth));
        if (miss > thickness) continue;

        float weight = facing * (1 - 0.9 * miss / thickness);
        radiance += _AgesGiCardRadiance.Load(int3(texel, 0)).rgb * weight;
        total += weight;
    }
    if (total <= 0) return false;
    radiance /= total;
    return true;
}

// Radiance seen along a ray that hit the distance field at hitT. Uncovered hits are black.
float3 AgesGiHitRadiance(float3 origin, float3 direction, float hitT)
{
    float3 p = origin + direction * hitT;
    float d, voxel; int level;
    AgesGiDistance(p, d, voxel, level);
    float3 n = AgesGiDistanceNormal(p, -direction);
    float3 radiance;
    AgesGiSampleSurfaceCache(p - n * d, n, max(voxel * 1.5, AgesGiMetres(0.05)), radiance);
    return radiance;
}

#endif // AGES_GI_WORLD_TRACE_HLSL
