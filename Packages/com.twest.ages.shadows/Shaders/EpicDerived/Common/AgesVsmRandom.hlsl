// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/RandomPCG.ush
// Original: Engine/Shaders/Private/RandomInterleavedGradientNoise.ush
// Original: Engine/Shaders/Private/MonteCarlo.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_VSM_RANDOM_HLSL
#define AGES_VSM_RANDOM_HLSL

uint3 AgesVsmRand3Pcg16(int3 p)
{
    uint3 v = uint3(p);
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    // only the top 16 bits are well shuffled
    return v >> 16u;
}

// 0..1; the pattern shifts with the frame id.
float AgesVsmInterleavedGradientNoise(float2 uv, float frameId)
{
    uv += frameId * (float2(47.0f, 17.0f) * 0.695f);
    const float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(uv, magic.xy)));
}

float2 AgesVsmHammersley16(uint index, uint numSamples, uint2 random)
{
    const float e1 = frac(float(index) / float(numSamples) + float(random.x) * (1.0f / 65536.0f));
    const float e2 = float((reversebits(index) >> 16u) ^ random.y) * (1.0f / 65536.0f);
    return float2(e1, e2);
}

float2 AgesVsmUniformSampleDiskConcentric(float2 e)
{
    const float2 p = 2.0f * e - 0.99999994f;
    const float2 a = abs(p);
    const float lo = min(a.x, a.y);
    const float hi = max(a.x, a.y);
    const float epsilon = 5.42101086243e-20f;   // 2^-64, avoids 0/0
    const float phi = (3.14159265f / 4.0f) * (lo / (hi + epsilon) + 2.0f * float(a.y >= a.x));
    // copy the sign bits of p
    const uint signMask = 0x80000000u;
    const float2 disk = asfloat((asuint(float2(cos(phi), sin(phi))) & ~signMask) | (asuint(p) & signMask));
    return disk * hi;
}

#endif // AGES_VSM_RANDOM_HLSL
