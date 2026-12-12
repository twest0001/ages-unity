// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsSampling.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Stratified weighted reservoir sampling: one reservoir per sample, one random
// number each, rescaled after every accept or reject.
#ifndef AGES_ML_LIGHT_SAMPLER_HLSL
#define AGES_ML_LIGHT_SAMPLER_HLSL

#include "AgesMLSampleCommon.hlsl"

#define AGES_ML_ONE_MINUS_EPS 0.999999

struct AgesMLCandidate
{
    uint  lightIndex;
    bool  wasVisible;
    float weight;
};

// bits 0..14 light, 16..30 half weight, 31 was visible.
uint AgesMLPackCandidate(AgesMLCandidate c)
{
    uint packed = c.lightIndex & 0x7FFFu;
    packed |= (f32tof16(min(c.weight, AGES_ML_MAX_PACKED_FLOAT)) & 0x7FFFu) << 16;
    packed |= c.wasVisible ? (1u << 31) : 0u;
    return packed;
}

AgesMLCandidate AgesMLUnpackCandidate(uint packed)
{
    AgesMLCandidate c;
    c.lightIndex = packed & 0x7FFFu;
    c.wasVisible = (packed & (1u << 31)) != 0;
    c.weight = f16tof32((packed >> 16) & 0x7FFFu);
    return c;
}

struct AgesMLLightSampler
{
    uint  packedSamples[AGES_ML_MAX_SAMPLES];
    float lightIndexRandom[AGES_ML_MAX_SAMPLES];
    float weightSum;
    uint  count;
};

AgesMLLightSampler AgesMLInitLightSampler(float randomScalar, uint count)
{
    AgesMLLightSampler sampler_;
    sampler_.weightSum = 0.0;
    sampler_.count = count;
    AgesMLCandidate none;
    none.lightIndex = AGES_ML_NO_LIGHT;
    none.wasVisible = true;
    none.weight = 0.0;
    [unroll]
    for (uint i = 0; i < AGES_ML_MAX_SAMPLES; ++i)
    {
        sampler_.packedSamples[i] = AgesMLPackCandidate(none);
        sampler_.lightIndexRandom[i] = (randomScalar + float(i)) / float(count);
    }
    return sampler_;
}

void AgesMLAddLightSample(inout AgesMLLightSampler sampler_, float sampleWeight, uint lightIndex, bool wasVisible)
{
    float tau = sampler_.weightSum / (sampler_.weightSum + sampleWeight);
    sampler_.weightSum += sampleWeight;

    [unroll]
    for (uint i = 0; i < AGES_ML_MAX_SAMPLES; ++i)
    {
        if (i >= sampler_.count) break;
        if (sampler_.lightIndexRandom[i] < tau)
        {
            sampler_.lightIndexRandom[i] /= tau;
        }
        else
        {
            sampler_.lightIndexRandom[i] = (sampler_.lightIndexRandom[i] - tau) / (1.0 - tau);
            AgesMLCandidate c;
            c.lightIndex = lightIndex;
            c.wasVisible = wasVisible;
            c.weight = sampleWeight;
            sampler_.packedSamples[i] = AgesMLPackCandidate(c);
        }
        sampler_.lightIndexRandom[i] = clamp(sampler_.lightIndexRandom[i], 0.0, AGES_ML_ONE_MINUS_EPS);
    }
}

#endif
