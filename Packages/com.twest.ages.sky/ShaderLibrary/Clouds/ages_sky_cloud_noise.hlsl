// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Regenerates the cloud noise at run time (AGES_SKY_DIRTY_CLOUD_NOISE): the
// same noise as Editor/NoiseGen/AgesSkyCloudNoise.cs, change both together.
// Dispatch size / numthreads over each output texture. The seed is element 0 of
// AgesSkyCloudNoiseSeed. The blue-noise texture does not depend on it.
//
// Methods, implemented from their publications:
//   Gradient noise: Perlin, "Improving Noise", SIGGRAPH 2002.
//   Cellular noise: Worley, "A Cellular Texture Basis Function", SIGGRAPH 1996.
//   Perlin-Worley cloud shapes: Schneider, SIGGRAPH 2015.
#include "../ages_sky_random.hlsl"
#include "ages_sky_cloud_bindings.hlsl"

#define SHAPE_SALT 0x53484150u
#define DETAIL_SALT 0x44455441u
#define COVERAGE_SALT 0x434F5645u

#define SHAPE_LOW 0.45
#define SHAPE_HIGH 0.95
#define DETAIL_LOW 0.20
#define DETAIL_HIGH 0.75
#define COVERAGE_LOW 0.25
#define COVERAGE_HIGH 0.85

uint NoiseKey(uint salt)
{
    return AgesSkyPcg(AgesSkyPcg(AgesSkyCloudNoiseSeed[0]) + salt);
}

float Contrast(float v, float low, float high)
{
    return saturate((v - low) / (high - low));
}

// PCG3 of a lattice cell that wraps every `period` cells.
uint3 HashCell(int3 cell, int period, uint key)
{
    return AgesSkyPcg3(uint3(cell + period) % (uint)period + key * uint3(1u, 3u, 5u));
}

float Gradient(int3 cell, int period, uint key, float3 d)
{
    uint h = HashCell(cell, period, key).x >> 28;
    float a = h < 8u ? d.x : d.y;
    float b = h < 4u ? d.y : (h == 12u || h == 14u ? d.x : d.z);
    return ((h & 1u) != 0u ? -a : a) + ((h & 2u) != 0u ? -b : b);
}

// Position in cells; about [-1, 1].
float Perlin(float3 p, int period, uint key)
{
    int3 i = (int3)floor(p);
    float3 f = p - i;
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = lerp(Gradient(i, period, key, f),
                   Gradient(i + int3(1, 0, 0), period, key, f - float3(1, 0, 0)), t.x);
    float b = lerp(Gradient(i + int3(0, 1, 0), period, key, f - float3(0, 1, 0)),
                   Gradient(i + int3(1, 1, 0), period, key, f - float3(1, 1, 0)), t.x);
    float c = lerp(Gradient(i + int3(0, 0, 1), period, key, f - float3(0, 0, 1)),
                   Gradient(i + int3(1, 0, 1), period, key, f - float3(1, 0, 1)), t.x);
    float d = lerp(Gradient(i + int3(0, 1, 1), period, key, f - float3(0, 1, 1)),
                   Gradient(i + int3(1, 1, 1), period, key, f - float3(1, 1, 1)), t.x);
    return lerp(lerp(a, b, t.y), lerp(c, d, t.y), t.z);
}

float PerlinFbm(float3 uvw, int frequency, int octaves, uint key)
{
    float sum = 0.0, total = 0.0, amplitude = 1.0;
    for (int i = 0; i < octaves; i++)
    {
        int f = frequency << i;
        sum += amplitude * Perlin(uvw * f, f, key + (uint)i);
        total += amplitude;
        amplitude *= 0.5;
    }
    return sum / total;
}

// 1 at a feature point, 0 one cell away or further.
float Worley(float3 p, int period, uint key)
{
    int3 i = (int3)floor(p);
    float best = 1.0;
    for (int z = -1; z <= 1; z++)
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++)
            {
                int3 cell = i + int3(x, y, z);
                uint3 h = HashCell(cell, period, key);
                float3 d = float3(cell) +
                           float3(AgesSkyUintToUnit(h.x), AgesSkyUintToUnit(h.y), AgesSkyUintToUnit(h.z)) - p;
                best = min(best, dot(d, d));
            }
    return 1.0 - sqrt(best);
}

float Worley2(float2 p, int period, uint key)
{
    int2 i = (int2)floor(p);
    float best = 1.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
        {
            int2 cell = i + int2(x, y);
            uint3 h = HashCell(int3(cell, 0), period, key);
            float2 d = float2(cell) + float2(AgesSkyUintToUnit(h.x), AgesSkyUintToUnit(h.y)) - p;
            best = min(best, dot(d, d));
        }
    return 1.0 - sqrt(best);
}

float WorleyFbm(float3 uvw, int frequency, uint key)
{
    int f2 = frequency * 2, f4 = frequency * 4;
    return 0.625 * Worley(uvw * frequency, frequency, key) +
           0.25 * Worley(uvw * f2, f2, key + 1u) +
           0.125 * Worley(uvw * f4, f4, key + 2u);
}

[numthreads(4, 4, 4)]
void AgesSkyCloudShapeNoiseCS(uint3 id : SV_DispatchThreadID)
{
    float3 size;
    AgesSkyCloudShapeNoiseUav.GetDimensions(size.x, size.y, size.z);
    if (any(float3(id) >= size))
        return;
    float3 uvw = (id + 0.5) / size;

    uint key = NoiseKey(SHAPE_SALT);
    float perlin = saturate(PerlinFbm(uvw, 4, 4, key) * 0.8 + 0.5);
    float worley = WorleyFbm(uvw, 4, key + 100u);
    AgesSkyCloudShapeNoiseUav[id] = Contrast(worley + perlin * (1.0 - worley), SHAPE_LOW, SHAPE_HIGH);
}

[numthreads(4, 4, 4)]
void AgesSkyCloudDetailNoiseCS(uint3 id : SV_DispatchThreadID)
{
    float3 size;
    AgesSkyCloudDetailNoiseUav.GetDimensions(size.x, size.y, size.z);
    if (any(float3(id) >= size))
        return;
    float3 uvw = (id + 0.5) / size;

    AgesSkyCloudDetailNoiseUav[id] = Contrast(WorleyFbm(uvw, 2, NoiseKey(DETAIL_SALT)), DETAIL_LOW, DETAIL_HIGH);
}

[numthreads(8, 8, 1)]
void AgesSkyCloudCoverageNoiseCS(uint3 id : SV_DispatchThreadID)
{
    float2 size;
    AgesSkyCloudCoverageMapUav.GetDimensions(size.x, size.y);
    if (any(float2(id.xy) >= size))
        return;
    float2 uv = (id.xy + 0.5) / size;

    uint key = NoiseKey(COVERAGE_SALT);
    float perlin = saturate(PerlinFbm(float3(uv, 0.5 / 4.0), 4, 5, key) * 0.9 + 0.5);
    float clumps = Worley2(uv * 8.0, 8, key + 100u);
    AgesSkyCloudCoverageMapUav[id.xy] = Contrast(perlin * 0.7 + clumps * 0.3, COVERAGE_LOW, COVERAGE_HIGH);
}
