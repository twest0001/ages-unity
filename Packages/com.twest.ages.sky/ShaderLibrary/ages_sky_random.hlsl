// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Hashes and screen-space noise, written from the published methods:
//   PCG hashing: Jarzynski and Olano, "Hash Functions for GPU Rendering", 2020.
//   Interleaved gradient noise: Jimenez, SIGGRAPH 2014.
#ifndef AGES_SKY_RANDOM_HLSL
#define AGES_SKY_RANDOM_HLSL

uint AgesSkyPcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uint3 AgesSkyPcg3(uint3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v;
}

// [0, 1)
float AgesSkyUintToUnit(uint v)
{
    return (v >> 8) * (1.0 / 16777216.0);
}

float3 AgesSkyRandom3(uint3 seed)
{
    uint3 h = AgesSkyPcg3(seed);
    return float3(AgesSkyUintToUnit(h.x), AgesSkyUintToUnit(h.y), AgesSkyUintToUnit(h.z));
}

// [0, 1), low-discrepancy across neighbouring pixels. `frame` shifts the pattern
// so that a temporal filter sees a different value each frame; pass 0 to freeze it.
float AgesSkyInterleavedGradientNoise(float2 pixel, float frame)
{
    pixel += frame * 5.588238;
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

#endif
