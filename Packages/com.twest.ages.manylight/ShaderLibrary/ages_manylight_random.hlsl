// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Our own random numbers: PCG hash (Jarzynski & Olano 2020), xxHash32 of one word
// (from the public xxHash specification), interleaved gradient noise (Jimenez 2014)
// and the R2 sequence (Roberts 2018). A generated blue-noise texture replaces the
// per-pixel noise later.
#ifndef AGES_MANYLIGHT_RANDOM_HLSL
#define AGES_MANYLIGHT_RANDOM_HLSL

uint AgesMLPcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uint AgesMLXxHash32(uint v)
{
    uint h = 374761393u + 4u;
    h += v * 3266489917u;
    h = ((h << 17) | (h >> 15)) * 668265263u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

// [0, 1)
float AgesMLNoiseScalar(uint2 pixel, uint frameIndex)
{
    float2 p = float2(pixel) + 5.588238 * float(frameIndex & 63u);
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

float2 AgesMLNoiseVec2(uint2 pixel, uint frameIndex)
{
    uint seed = AgesMLPcg(pixel.x + AgesMLPcg(pixel.y));
    float2 offset = float2(seed & 0xFFFFu, seed >> 16) / 65536.0;
    return frac(offset + float(frameIndex & 1023u) * float2(0.754877666, 0.569840291));
}

#endif
