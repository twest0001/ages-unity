// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/LandscapeVertexFactory.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Continuous level of detail: per-component LOD, edge LOD shared with the
// neighbour, and morphing between a LOD and the next.
#ifndef AGES_TERRAIN_MORPH_HLSL
#define AGES_TERRAIN_MORPH_HLSL

StructuredBuffer<float> _AgesSectionLod;   // one per component
TEXTURE2D(_AgesHeight);
int _AgesComponentsX, _AgesComponentsY, _AgesSubsections, _AgesSubsectionVerts, _AgesLodCount;
float _AgesInvLodBlendRange;
float4 _AgesSpacing;                       // right, forward, height step

float AgesTerrainSectionLod(int2 component)
{
    component = clamp(component, int2(0, 0), int2(_AgesComponentsX - 1, _AgesComponentsY - 1));
    return min(_AgesSectionLod[component.y * _AgesComponentsX + component.x], (float)(_AgesLodCount - 1));
}

float AgesTerrainCalcLod(int2 component, float2 xyInSubsection, float2 subsection)
{
    float2 xy = (xyInSubsection + subsection) / (float)_AgesSubsections;
    // 1 at the component border, 0 at the centre
    float2 delta = xy * 2.0 - 1.0;
    float2 absDelta = abs(delta);
    float lb = max(absDelta.x, absDelta.y);
    lb = saturate(1.0 - (1.0 - lb) * _AgesInvLodBlendRange);

    int2 neighbour = absDelta.x > absDelta.y ? int2((int)sign(delta.x), 0) : int2(0, (int)sign(delta.y));
    float centre = AgesTerrainSectionLod(component);
    // Both sides of an edge agree on the larger of the two levels.
    float edge = max(centre, AgesTerrainSectionLod(component + neighbour));
    return lerp(centre, edge, lb);
}

float AgesTerrainDecodeHeight(float2 packedHeight)
{
    float value = round(packedHeight.x * 255.0) * 256.0 + round(packedHeight.y * 255.0);
    return (value - 32768.0) * _AgesSpacing.z;
}

struct AgesTerrainVertex
{
    float3 local;     // right, forward, up, relative to the terrain origin
    float3 normal;    // right, forward, up
    float2 grid;      // sample coordinates
};

// `vertex` is the integer grid position in the subsection mesh of `meshLod`.
AgesTerrainVertex AgesTerrainMorph(int2 component, int2 subsection, int meshLod, int2 vertex)
{
    int meshVerts = _AgesSubsectionVerts >> meshLod;
    float2 xy = (float2)vertex / (float)(meshVerts - 1);
    float calculated = AgesTerrainCalcLod(component, xy, (float2)subsection);
    int lod = (int)floor(calculated);
    float alpha = calculated - (float)lod;
    int nextLod = min(lod + 1, _AgesLodCount - 1);

    int2 actual = vertex >> (lod - meshLod);
    int2 nextCoords = actual >> 1;
    float2 position = (float2)actual / (float)((_AgesSubsectionVerts >> lod) - 1);
    float2 nextPosition = (float2)nextCoords / (float)(max(_AgesSubsectionVerts >> (lod + 1), 2) - 1);

    int2 tile = component * _AgesSubsections + subsection;
    float4 a = LOAD_TEXTURE2D_LOD(_AgesHeight, tile * (_AgesSubsectionVerts >> lod) + actual, lod);
    float4 b = LOAD_TEXTURE2D_LOD(_AgesHeight, tile * (_AgesSubsectionVerts >> nextLod) + (nextLod > lod ? nextCoords : actual), nextLod);

    float2 local = lerp(position, nextPosition, alpha);
    float2 grid = ((float2)tile + local) * (float)(_AgesSubsectionVerts - 1);
    float2 n = lerp(a.ba, b.ba, alpha) * 2.0 - 1.0;

    AgesTerrainVertex result;
    result.local = float3(grid * _AgesSpacing.xy, lerp(AgesTerrainDecodeHeight(a.rg), AgesTerrainDecodeHeight(b.rg), alpha));
    result.normal = float3(n, sqrt(max(1.0 - dot(n, n), 0.0)));
    result.grid = grid;
    return result;
}

#endif
