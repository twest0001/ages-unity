// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <S>/Radiosity/<P>Radiosity.usf and .ush; UniformSampleHemisphere
//           of Engine/Shaders/Private/MonteCarlo.ush
//           (placeholders: docs/systems/gi/DESIGN.md section 1)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Indirect lighting of card texels. One probe per 4x4 texels, placed at a
// jittered texel, traces 4x4 uniform hemisphere directions into last frame's
// cache. Probe radiance is filtered with the four neighbouring probes, projected
// to two-band SH, interpolated per texel and accumulated over a few updates.
//   AgesGiRadiosityTrace    trace atlas, laid out like the card atlas
//   AgesGiRadiosityFilter   filtered trace atlas
//   AgesGiRadiosityProjectSh  one SH texel per probe, atlas / 4
//   AgesGiRadiosityIntegrate  irradiance into the indirect atlas
// All four run over the same list of 8x8 card tiles (2x2 probes each).
// Changed: no card pages or mips (cards are contiguous rectangles), one frame
// index jitters all cards, the unblurred-noise sample position is used, probe
// occlusion (off by default there) is not ported.
// Included by SurfaceCacheLighting.hlsl, which declares the card textures.
#ifndef AGES_GI_SURFACE_CACHE_RADIOSITY_HLSL
#define AGES_GI_SURFACE_CACHE_RADIOSITY_HLSL

#include "AgesGiSh.hlsl"

#define AGES_GI_RADIOSITY_SPACING 4u            // texels per probe, and directions per probe edge
#define AGES_GI_RADIOSITY_PLANE_DEPTH_SCALE -100.0
#define AGES_GI_RADIOSITY_MAX_RAY_INTENSITY 40.0

Texture2D<float4> _AgesGiRadiosityTrace;        // a: 1 where a probe traced
Texture2D<float4> _AgesGiRadiosityFiltered;
Texture2D<float4> _AgesGiRadiosityShR;
Texture2D<float4> _AgesGiRadiosityShG;
Texture2D<float4> _AgesGiRadiosityShB;
RWTexture2D<float4> _AgesGiRadiosityShROut;
RWTexture2D<float4> _AgesGiRadiosityShGOut;
RWTexture2D<float4> _AgesGiRadiosityShBOut;

struct AgesGiRadiosityTile
{
    AgesGiCard card;
    uint2 atlas;    // atlas texel of the card's first texel
    uint2 size;     // card texels
    uint2 first;    // the tile's first texel in the card
};

AgesGiRadiosityTile AgesGiRadiosityTileOf(uint tileIndex)
{
    uint word = _AgesGiCardTiles[tileIndex];
    AgesGiRadiosityTile tile;
    tile.card = _AgesGiCards[word & 0xffffu];
    tile.atlas = AgesGiCardAtlasXY(tile.card);
    tile.size = AgesGiCardAtlasSize(tile.card);
    tile.first = uint2((word >> 16) & 0xffu, word >> 24) * AGES_GI_CARD_TILE;
    return tile;
}

uint AgesGiRadiosityFrames() { return max((uint)_AgesGiSurfaceParams.z, 1u); }

// Where the probe of a 4x4 block sits this frame.
uint2 AgesGiRadiosityJitter()
{
    uint frames = AgesGiRadiosityFrames();
    return uint2(AgesGiHammersley16(AgesGiFrame() % frames, frames, uint2(0x4ae4, 0x9bdb)) * AGES_GI_RADIOSITY_SPACING);
}

bool AgesGiRadiosityProbe(AgesGiRadiosityTile tile, uint2 probe, uint2 jitter, out float3 position, out float3 normal)
{
    position = 0;
    normal = 0;
    uint2 inCard = probe * AGES_GI_RADIOSITY_SPACING + jitter;
    if (any(inCard >= tile.size)) return false;
    float depth = _AgesGiCardDepth.Load(int3(tile.atlas + inCard, 0));
    if (depth >= 1) return false;
    position = AgesGiCardPosition(tile.card, (inCard + 0.5) / tile.size, depth);
    normal = normalize(_AgesGiCardNormal.Load(int3(tile.atlas + inCard, 0)).xyz * 2 - 1);
    return true;
}

// Uniform hemisphere, pdf 1 / (2 pi).
float3 AgesGiRadiosityRay(uint2 atlasProbe, uint2 directionTexel, float3 normal)
{
    uint frames = AgesGiRadiosityFrames();
    uint h = AgesGiHash(uint3(atlasProbe, 0));
    float2 center = AgesGiHammersley16(AgesGiFrame() % frames, frames, uint2(h & 0xffffu, h >> 16));
    float2 e = (directionTexel + center) / AGES_GI_RADIOSITY_SPACING;
    float phi = 2 * AGES_GI_PI * e.x;
    float cosTheta = e.y;
    float sinTheta = sqrt(1 - cosTheta * cosTheta);
    float3 local = float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    return mul(local, AgesGiTangentBasis(normal));
}

// Binary: whether the other probe lies near the plane of this surface.
float AgesGiRadiosityPlaneWeight(float3 position, float3 normal, float3 probePosition)
{
    float planeDistance = abs(dot(probePosition - position, normal));
    float relative = max(planeDistance / (length(probePosition - position) + AgesGiMetres(0.0001)), 0.1);
    return exp2(AGES_GI_RADIOSITY_PLANE_DEPTH_SCALE * relative * relative) > 0.01 ? 1 : 0;
}

[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiRadiosityTrace(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiRadiosityTile tile = AgesGiRadiosityTileOf(group.x);
    uint2 inCard = tile.first + local.xy;
    if (any(inCard >= tile.size)) return;
    uint2 probe = inCard / AGES_GI_RADIOSITY_SPACING;

    float3 position, normal;
    float4 result = 0;
    if (AgesGiRadiosityProbe(tile, probe, AgesGiRadiosityJitter(), position, normal))
    {
        float3 dir = AgesGiRadiosityRay(tile.atlas / AGES_GI_RADIOSITY_SPACING + probe,
                                        inCard % AGES_GI_RADIOSITY_SPACING, normal);
        float3 start = AgesGiRayStart(position, normal);
        float hitT;
        float3 radiance = AgesGiTraceDistanceField(start, dir, _AgesGiSurfaceParams.y, 48, hitT)
            ? AgesGiHitRadiance(start, dir, hitT) : AgesGiSky(dir);
        float peak = max(radiance.r, max(radiance.g, radiance.b));
        if (peak > AGES_GI_RADIOSITY_MAX_RAY_INTENSITY)
            radiance *= AGES_GI_RADIOSITY_MAX_RAY_INTENSITY / peak;
        result = float4(radiance, 1);
    }
    _AgesGiRadiosityTraceOut[tile.atlas + inCard] = result;
}

// The same direction of the four neighbouring probes, this one weighted twice.
[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiRadiosityFilter(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiRadiosityTile tile = AgesGiRadiosityTileOf(group.x);
    uint2 inCard = tile.first + local.xy;
    if (any(inCard >= tile.size)) return;
    int2 probe = int2(inCard / AGES_GI_RADIOSITY_SPACING);
    uint2 directionTexel = inCard % AGES_GI_RADIOSITY_SPACING;
    uint2 jitter = AgesGiRadiosityJitter();

    float4 center = _AgesGiRadiosityTrace.Load(int3(tile.atlas + inCard, 0));
    float3 position, normal;
    if (center.a > 0 && AgesGiRadiosityProbe(tile, probe, jitter, position, normal))
    {
        float3 radiance = center.rgb * 2;
        float total = 2;
        const int2 offsets[4] = { int2(0, 1), int2(1, 0), int2(0, -1), int2(-1, 0) };
        for (uint i = 0; i < 4; i++)
        {
            int2 other = probe + offsets[i];
            float3 otherPosition, otherNormal;
            if (any(other < 0) || !AgesGiRadiosityProbe(tile, other, jitter, otherPosition, otherNormal)) continue;
            float4 traced = _AgesGiRadiosityTrace.Load(int3(tile.atlas + uint2(other) * AGES_GI_RADIOSITY_SPACING + directionTexel, 0));
            float weight = traced.a > 0 ? AgesGiRadiosityPlaneWeight(position, normal, otherPosition) : 0;
            radiance += traced.rgb * weight;
            total += weight;
        }
        center.rgb = radiance / total;
    }
    _AgesGiRadiosityFilteredOut[tile.atlas + inCard] = center;
}

[numthreads(AGES_GI_CARD_TILE / 4, AGES_GI_CARD_TILE / 4, 1)]
void AgesGiRadiosityProjectSh(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiRadiosityTile tile = AgesGiRadiosityTileOf(group.x);
    uint2 inCard = tile.first + local.xy * AGES_GI_RADIOSITY_SPACING;
    if (any(inCard >= tile.size)) return;
    uint2 probe = inCard / AGES_GI_RADIOSITY_SPACING;
    uint2 atlasProbe = (tile.atlas + inCard) / AGES_GI_RADIOSITY_SPACING;

    float4 red = 0, green = 0, blue = 0;
    float3 position, normal;
    if (AgesGiRadiosityProbe(tile, probe, AgesGiRadiosityJitter(), position, normal))
    {
        for (uint y = 0; y < AGES_GI_RADIOSITY_SPACING; y++)
            for (uint x = 0; x < AGES_GI_RADIOSITY_SPACING; x++)
            {
                float3 radiance = _AgesGiRadiosityFiltered.Load(int3(tile.atlas + inCard + uint2(x, y), 0)).rgb;
                float4 basis = AgesGiShBasis(AgesGiRadiosityRay(atlasProbe, uint2(x, y), normal)).V0;
                red += basis * radiance.r;
                green += basis * radiance.g;
                blue += basis * radiance.b;
            }
        // radiance / pdf, over the number of directions
        float scale = 2 * AGES_GI_PI / (AGES_GI_RADIOSITY_SPACING * AGES_GI_RADIOSITY_SPACING);
        red *= scale;
        green *= scale;
        blue *= scale;
    }
    _AgesGiRadiosityShROut[atlasProbe] = red;
    _AgesGiRadiosityShGOut[atlasProbe] = green;
    _AgesGiRadiosityShBOut[atlasProbe] = blue;
}

[numthreads(AGES_GI_CARD_TILE, AGES_GI_CARD_TILE, 1)]
void AgesGiRadiosityIntegrate(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID)
{
    AgesGiTexel t;
    if (!AgesGiCardTexel(group.x, local.xy, t)) return;
    if (!t.covered)
    {
        _AgesGiCardIndirect[t.at] = 0;
        return;
    }
    AgesGiRadiosityTile tile = AgesGiRadiosityTileOf(group.x);
    uint2 jitter = AgesGiRadiosityJitter();
    int2 full = max(int2(tile.first + local.xy) - int2(jitter), 0);
    int2 probe00 = full / (int)AGES_GI_RADIOSITY_SPACING;
    // Expanded by one texel, so no probe's weight is zero when others are rejected.
    float2 f = (full - probe00 * (int)AGES_GI_RADIOSITY_SPACING + 1.0) / (AGES_GI_RADIOSITY_SPACING + 2.0);

    float4 red = 0, green = 0, blue = 0;
    float total = 0;
    for (uint i = 0; i < 4; i++)
    {
        uint2 corner = uint2(i & 1u, i >> 1);
        uint2 probe = uint2(probe00) + corner;
        float3 position, normal;
        if (!AgesGiRadiosityProbe(tile, probe, jitter, position, normal)) continue;
        uint2 block = tile.atlas + probe * AGES_GI_RADIOSITY_SPACING;
        if (_AgesGiRadiosityFiltered.Load(int3(block, 0)).a <= 0) continue;     // not traced yet
        float bilinear = (corner.x ? f.x : 1 - f.x) * (corner.y ? f.y : 1 - f.y);
        float weight = min(bilinear, AgesGiRadiosityPlaneWeight(t.position, t.normal, position));
        uint2 atlasProbe = block / AGES_GI_RADIOSITY_SPACING;
        red += _AgesGiRadiosityShR.Load(int3(atlasProbe, 0)) * weight;
        green += _AgesGiRadiosityShG.Load(int3(atlasProbe, 0)) * weight;
        blue += _AgesGiRadiosityShB.Load(int3(atlasProbe, 0)) * weight;
        total += weight;
    }
    float4 transfer = AgesGiShDiffuseTransfer(t.normal).V0;
    float3 irradiance = max(0, float3(dot(red, transfer), dot(green, transfer), dot(blue, transfer)));
    if (total > 0) irradiance /= total;

    // The count is zero on cleared rectangles, so their first update is taken whole.
    float4 history = _AgesGiCardIndirect[t.at];
    float frames = AgesGiRadiosityFrames();
    float count = min(history.a, frames);
    _AgesGiCardIndirect[t.at] = float4(lerp(history.rgb, irradiance, 1 / (1 + count)), min(count + 1, frames));
}

#endif // AGES_GI_SURFACE_CACHE_RADIOSITY_HLSL
