// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code (a 5.9 port of direct lighting is still to do). Lighting of surface
// cache card texels, over a list of 8x8 card tiles:
//   AgesGiSurfaceReset     clear rectangles that were captured again
//   AgesGiSurfaceDirect    irradiance from the lights, distance field shadows
//   AgesGiRadiosity*       indirect irradiance (EpicDerived/SurfaceCacheRadiosity.hlsl)
//   AgesGiSurfaceCombine   outgoing radiance
// A tile word is card index | tile x << 16 | tile y << 24.
#ifndef AGES_GI_SURFACE_CACHE_LIGHTING_HLSL
#define AGES_GI_SURFACE_CACHE_LIGHTING_HLSL

#include "AgesGiGpu.hlsl"
#include "../EpicDerived/AgesGiSampling.hlsl"
#include "AgesGiWorldTrace.hlsl"

StructuredBuffer<uint> _AgesGiCardTiles;
StructuredBuffer<AgesGiLight> _AgesGiLights;
Texture2D<float4> _AgesGiCardAlbedo;
Texture2D<float4> _AgesGiCardNormal;      // world space, 0..1 encoded
Texture2D<float4> _AgesGiCardEmissive;
Texture2D<float4> _AgesGiCardDirectRead;
Texture2D<float4> _AgesGiCardIndirectRead;
RWTexture2D<float4> _AgesGiCardDirect;
RWTexture2D<float4> _AgesGiCardIndirect;  // a: updates in the average
RWTexture2D<float4> _AgesGiCardRadianceOut;
RWTexture2D<float4> _AgesGiRadiosityTraceOut;
RWTexture2D<float4> _AgesGiRadiosityFilteredOut;
float4 _AgesGiSurfaceParams;              // x: shadow distance, y: ray distance, z: indirect history

struct AgesGiTexel
{
    uint2 at;
    float3 position;
    float3 normal;
    bool covered;
};

bool AgesGiCardTexel(uint tileIndex, uint2 local, out AgesGiTexel t)
{
    uint word = _AgesGiCardTiles[tileIndex];
    AgesGiCard card = _AgesGiCards[word & 0xffffu];
    uint2 inCard = uint2((word >> 16) & 0xffu, word >> 24) * AGES_GI_CARD_TILE + local;
    uint2 size = AgesGiCardAtlasSize(card);
    t.at = AgesGiCardAtlasXY(card) + inCard;
    t.position = 0;
    t.normal = 0;
    t.covered = false;
    if (any(inCard >= size)) return false;
    float depth = _AgesGiCardDepth.Load(int3(t.at, 0));
    if (depth < 1)
    {
        t.position = AgesGiCardPosition(card, (inCard + 0.5) / size, depth);
        t.normal = normalize(_AgesGiCardNormal.Load(int3(t.at, 0)).xyz * 2 - 1);
        t.covered = true;
    }
    return true;
}

// A start point clear of the surface's own distance field.
float3 AgesGiRayStart(float3 p, float3 n)
{
    float d, voxel; int level;
    return p + n * (AgesGiDistance(p, d, voxel, level) ? voxel : AgesGiMetres(0.02));
}

// Newly captured or moved atlas rectangles start with no light and no history.
[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiSurfaceReset(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiTexel t;
    if (!AgesGiCardTexel(group.x, local.xy, t)) return;
    _AgesGiCardDirect[t.at] = 0;
    _AgesGiCardIndirect[t.at] = 0;
    _AgesGiCardRadianceOut[t.at] = 0;
    _AgesGiRadiosityTraceOut[t.at] = 0;
    _AgesGiRadiosityFilteredOut[t.at] = 0;
}

[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiSurfaceDirect(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiTexel t;
    if (!AgesGiCardTexel(group.x, local.xy, t)) return;
    float3 irradiance = 0;
    if (t.covered)
    {
        float3 start = AgesGiRayStart(t.position, t.normal);
        for (uint i = 0; i < (uint)_AgesGiLightCount.x; i++)
        {
            AgesGiLight light = _AgesGiLights[i];
            float3 toLight;
            float reach = _AgesGiSurfaceParams.x;
            float attenuation = 1;
            if (light.type == 0)
                toLight = -light.direction;
            else
            {
                float3 delta = light.position - t.position;
                float dist = length(delta);
                toLight = delta / max(dist, 1e-5);
                reach = dist;
                float fade = saturate(1 - pow(dist / light.range, 4));
                attenuation = fade * fade / max(dist * dist, AgesGiMetres(0.01) * AgesGiMetres(0.01));
                if (light.type == 2)
                {
                    float cone = saturate((dot(-toLight, light.direction) - light.spotCos) / max(1 - light.spotCos, 1e-4) * 4);
                    attenuation *= cone * cone;
                }
            }
            float nl = dot(t.normal, toLight);
            if (nl <= 0 || attenuation <= 0) continue;
            float hitT;
            if (AgesGiTraceDistanceField(start, toLight, reach, 48, hitT)) continue;
            irradiance += light.color * (nl * attenuation);
        }
    }
    _AgesGiCardDirect[t.at] = float4(irradiance, 1);
}

[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiSurfaceCombine(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiTexel t;
    if (!AgesGiCardTexel(group.x, local.xy, t)) return;
    float3 albedo = _AgesGiCardAlbedo.Load(int3(t.at, 0)).rgb;
    float3 emissive = _AgesGiCardEmissive.Load(int3(t.at, 0)).rgb;
    float3 irradiance = _AgesGiCardDirectRead.Load(int3(t.at, 0)).rgb + _AgesGiCardIndirectRead.Load(int3(t.at, 0)).rgb;
    float3 radiance = t.covered ? albedo / AGES_GI_PI * irradiance + emissive : 0;
    _AgesGiCardRadianceOut[t.at] = float4(radiance, 1);
}

#include "../EpicDerived/SurfaceCacheRadiosity.hlsl"

#endif // AGES_GI_SURFACE_CACHE_LIGHTING_HLSL
