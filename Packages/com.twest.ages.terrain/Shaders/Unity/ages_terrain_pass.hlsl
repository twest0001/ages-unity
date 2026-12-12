// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Resources, vertex fetch and layer sampling shared by every pass.
#ifndef AGES_TERRAIN_PASS_HLSL
#define AGES_TERRAIN_PASS_HLSL

#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.twest.ages.terrain/Shaders/EpicDerived/ages_terrain_morph.hlsl"
#include "Packages/com.twest.ages.terrain/Shaders/EpicDerived/ages_terrain_layer_blend.hlsl"

StructuredBuffer<uint4> _AgesInstances;    // component, sub x, sub y, lod
int _AgesFirstInstance, _AgesLayerCount;
float3 _AgesOrigin;
TEXTURE2D(_AgesVisibility);
TEXTURE2D_ARRAY(_AgesWeights);
SAMPLER(sampler_linear_clamp);
SAMPLER(sampler_trilinear_repeat);
float4 _AgesLayerTint[16];
float4 _AgesLayerParams[16];               // 1/tiling, smoothness, blend, has normal
TEXTURE2D(_AgesAlbedo0); TEXTURE2D(_AgesNormal0); TEXTURE2D(_AgesMask0);
TEXTURE2D(_AgesAlbedo1); TEXTURE2D(_AgesNormal1); TEXTURE2D(_AgesMask1);
TEXTURE2D(_AgesAlbedo2); TEXTURE2D(_AgesNormal2); TEXTURE2D(_AgesMask2);
TEXTURE2D(_AgesAlbedo3); TEXTURE2D(_AgesNormal3); TEXTURE2D(_AgesMask3);
TEXTURE2D(_AgesAlbedo4); TEXTURE2D(_AgesNormal4); TEXTURE2D(_AgesMask4);
TEXTURE2D(_AgesAlbedo5); TEXTURE2D(_AgesNormal5); TEXTURE2D(_AgesMask5);
TEXTURE2D(_AgesAlbedo6); TEXTURE2D(_AgesNormal6); TEXTURE2D(_AgesMask6);
TEXTURE2D(_AgesAlbedo7); TEXTURE2D(_AgesNormal7); TEXTURE2D(_AgesMask7);
TEXTURE2D(_AgesAlbedo8); TEXTURE2D(_AgesNormal8); TEXTURE2D(_AgesMask8);
TEXTURE2D(_AgesAlbedo9); TEXTURE2D(_AgesNormal9); TEXTURE2D(_AgesMask9);
TEXTURE2D(_AgesAlbedo10); TEXTURE2D(_AgesNormal10); TEXTURE2D(_AgesMask10);
TEXTURE2D(_AgesAlbedo11); TEXTURE2D(_AgesNormal11); TEXTURE2D(_AgesMask11);
TEXTURE2D(_AgesAlbedo12); TEXTURE2D(_AgesNormal12); TEXTURE2D(_AgesMask12);
TEXTURE2D(_AgesAlbedo13); TEXTURE2D(_AgesNormal13); TEXTURE2D(_AgesMask13);
TEXTURE2D(_AgesAlbedo14); TEXTURE2D(_AgesNormal14); TEXTURE2D(_AgesMask14);
TEXTURE2D(_AgesAlbedo15); TEXTURE2D(_AgesNormal15); TEXTURE2D(_AgesMask15);

struct AgesVaryings
{
    float4 positionCS : SV_POSITION;
    float3 positionWS : TEXCOORD0;
    float3 normalWS : TEXCOORD1;
    float2 grid : TEXCOORD2;
    float2 weightUv : TEXCOORD3;
    float fogFactor : TEXCOORD4;
    nointerpolation float lod : TEXCOORD5;
};

AgesTerrainVertex AgesFetchVertex(uint vertexId, uint instanceId, out float2 weightUv)
{
    uint4 instance = _AgesInstances[_AgesFirstInstance + instanceId];
    int2 component = int2(instance.x % (uint)_AgesComponentsX, instance.x / (uint)_AgesComponentsX);
    int2 subsection = int2(instance.yz);
    int lod = (int)instance.w;
    int side = _AgesSubsectionVerts >> lod;
    int2 vertex = int2((int)vertexId % side, (int)vertexId / side);
    AgesTerrainVertex v = AgesTerrainMorph(component, subsection, lod, vertex);

    int2 tile = component * _AgesSubsections + subsection;
    float2 inTile = v.grid - (float2)(tile * (_AgesSubsectionVerts - 1));
    float2 atlas = float2(_AgesComponentsX, _AgesComponentsY) * (float)(_AgesSubsections * _AgesSubsectionVerts);
    weightUv = ((float2)(tile * _AgesSubsectionVerts) + inTile + 0.5) / atlas;
    return v;
}

float _AgesDebugLod;                       // 0..1, global: colour by level of detail

float AgesInstanceLod(uint instanceId) { return (float)_AgesInstances[_AgesFirstInstance + instanceId].w; }

float3 AgesDebugLodTint(float3 albedo, float lod)
{
    static const float3 colours[6] = { float3(0.8, 0.1, 0.1), float3(0.9, 0.55, 0.05), float3(0.8, 0.8, 0.1),
                                       float3(0.1, 0.7, 0.2), float3(0.1, 0.4, 0.9), float3(0.6, 0.2, 0.8) };
    return lerp(albedo, colours[min((int)lod, 5)], _AgesDebugLod * 0.75);
}

float3 AgesToWorld(float3 rfu) { return _AgesOrigin + float3(rfu.x, rfu.z, rfu.y); }

// Discards fragments of removed cells (visibility of the cell's first sample).
void AgesClipHoles(float2 grid)
{
    int quads = _AgesSubsections * (_AgesSubsectionVerts - 1);
    int2 last = int2(_AgesComponentsX, _AgesComponentsY) * quads - 1;
    int2 sample = clamp((int2)floor(grid), int2(0, 0), last);
    int2 component = sample / quads;
    int2 inComponent = sample - component * quads;
    int2 subsection = inComponent / (_AgesSubsectionVerts - 1);
    int2 texel = (component * _AgesSubsections + subsection) * _AgesSubsectionVerts
               + inComponent - subsection * (_AgesSubsectionVerts - 1);
    clip(170.5 / 255.0 - LOAD_TEXTURE2D_LOD(_AgesVisibility, texel, 0).r);
}

struct AgesSurface
{
    float3 albedo;
    float3 normalTS;
    float smoothness;
};

#define AGES_LAYER_CASE(i) case i: \
    albedo = SAMPLE_TEXTURE2D(_AgesAlbedo##i, sampler_trilinear_repeat, uv).rgb; \
    normal = SAMPLE_TEXTURE2D(_AgesNormal##i, sampler_trilinear_repeat, uv); \
    height = SAMPLE_TEXTURE2D(_AgesMask##i, sampler_trilinear_repeat, uv).b; break;

void AgesSampleLayer(int layer, float2 ground, out float3 albedo, out float3 normalTS, out float height)
{
    float2 uv = ground * _AgesLayerParams[layer].x;
    float4 normal = float4(0.5, 0.5, 1.0, 1.0);
    albedo = 1.0;
    height = 0.0;
    [forcecase] switch (layer)
    {
        AGES_LAYER_CASE(0)
        AGES_LAYER_CASE(1)
        AGES_LAYER_CASE(2)
        AGES_LAYER_CASE(3)
        AGES_LAYER_CASE(4)
        AGES_LAYER_CASE(5)
        AGES_LAYER_CASE(6)
        AGES_LAYER_CASE(7)
        AGES_LAYER_CASE(8)
        AGES_LAYER_CASE(9)
        AGES_LAYER_CASE(10)
        AGES_LAYER_CASE(11)
        AGES_LAYER_CASE(12)
        AGES_LAYER_CASE(13)
        AGES_LAYER_CASE(14)
        AGES_LAYER_CASE(15)
        default: break;
    }
    albedo *= _AgesLayerTint[layer].rgb;
    normalTS = _AgesLayerParams[layer].w > 0.5 ? UnpackNormal(normal) : float3(0.0, 0.0, 1.0);
}

AgesSurface AgesBlendLayers(float2 ground, float2 weightUv)
{
    AgesSurface s;
    s.albedo = 0.5;
    s.normalTS = float3(0.0, 0.0, 1.0);
    s.smoothness = 0.1;
    if (_AgesLayerCount == 0) return s;

    float3 albedo = 0.0, normal = 0.0;
    float smoothness = 0.0, sum = 0.0;
    [loop] for (int i = 0; i < _AgesLayerCount; i++)
    {
        float weight = SAMPLE_TEXTURE2D_ARRAY_LOD(_AgesWeights, sampler_linear_clamp, weightUv, i / 4, 0)[i % 4];
        int blend = (int)_AgesLayerParams[i].z;
        if (blend == AGES_TERRAIN_BLEND_ALPHA || weight <= 0.0) continue;
        float3 a, n; float h;
        AgesSampleLayer(i, ground, a, n, h);
        if (blend == AGES_TERRAIN_BLEND_HEIGHT) weight = AgesTerrainHeightWeight(weight, h);
        albedo += a * weight;
        normal += n * weight;
        smoothness += _AgesLayerParams[i].y * weight;
        sum += weight;
    }
    float inverse = AgesTerrainInverseWeightSum(sum);
    albedo *= inverse;
    smoothness *= inverse;
    normal = sum > 0.0 ? normal * inverse : float3(0.0, 0.0, 1.0);

    [loop] for (int j = 0; j < _AgesLayerCount; j++)
    {
        if ((int)_AgesLayerParams[j].z != AGES_TERRAIN_BLEND_ALPHA) continue;
        float weight = SAMPLE_TEXTURE2D_ARRAY_LOD(_AgesWeights, sampler_linear_clamp, weightUv, j / 4, 0)[j % 4];
        if (weight <= 0.0) continue;
        float3 a, n; float h;
        AgesSampleLayer(j, ground, a, n, h);
        albedo = lerp(albedo, a, weight);
        normal = lerp(normal, n, weight);
        smoothness = lerp(smoothness, _AgesLayerParams[j].y, weight);
    }
    s.albedo = albedo;
    s.normalTS = normalize(normal + float3(0.0, 0.0, 1.0e-5));
    s.smoothness = smoothness;
    return s;
}

#endif
