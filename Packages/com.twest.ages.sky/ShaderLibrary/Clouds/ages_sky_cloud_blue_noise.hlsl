// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Screen-space blue noise that changes every frame: the 128^2 void-and-cluster
// texture, rotated through the unit interval by the golden ratio.
#ifndef AGES_SKY_CLOUD_BLUE_NOISE_HLSL
#define AGES_SKY_CLOUD_BLUE_NOISE_HLSL

#include "../ages_sky_bindings.hlsl"

#define AGES_SKY_CLOUD_BLUE_NOISE_SIZE 128u

// [0, 1)
float AgesSkyCloudBlueNoise(uint2 pixel, uint frame)
{
    float value = AGES_SKY_LOAD(AgesSkyBlueNoise, int3(pixel % AGES_SKY_CLOUD_BLUE_NOISE_SIZE, 0)).r;
    // The texture holds rank * 256 / count as a byte: centre it in its bin.
    value = value * (255.0 / 256.0) + 0.5 / 256.0;
    return frac(value + (frame % 64u) * 0.61803398875);
}

#endif
