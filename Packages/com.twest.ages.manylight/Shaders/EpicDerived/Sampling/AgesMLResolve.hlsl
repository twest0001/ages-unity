// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsShading.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Kernel Resolve, one thread per full-resolution pixel: shade the traced samples
// of one downsampled pixel with their weights, and write demodulated diffuse and
// specular lighting plus the shading confidence for the denoiser.
// The adapter defines AgesMLLoadSurface first.
#ifndef AGES_ML_RESOLVE_HLSL
#define AGES_ML_RESOLVE_HLSL

#include "../../../ShaderLibrary/ages_manylight_surface.hlsl"
#include "AgesMLSampleCommon.hlsl"

Texture2D<uint> _AgesMLSamples;
Texture2D<uint> _AgesMLPackedPixel;
RWTexture2D<float3> _AgesMLDiffuse;
RWTexture2D<float3> _AgesMLSpecular;
RWTexture2D<unorm float> _AgesMLConfidence;

// Which downsampled pixel shades this pixel; the classification pass picked the
// offset stochastically from the depth and normal weights.
bool AgesMLUpsampleCoord(uint2 pixel, out uint2 ds)
{
    ds = pixel;
    bool valid = true;
    if (AgesML_SampleLayout.x != 1u)
    {
        uint packed = _AgesMLPackedPixel[pixel];
        int2 base_;
        int2 offset;
        if (AgesML_SampleLayout.y == 1u)
        {
            int2 offsets[4] = { int2(0, 0), int2((pixel.x % 2u) == 0u ? -1 : 1, 0), int2(0, -1), int2(0, 1) };
            base_ = int2(pixel / uint2(2, 1));
            offset = offsets[(packed >> 4) & 3u];
        }
        else
        {
            base_ = int2(floor((float2(pixel) + 0.5) / 2.0 - 0.5));
            offset = int2((packed >> 4) & 1u, (packed >> 5) & 1u);
        }
        ds = uint2(clamp(base_ + offset, int2(0, 0), int2(AgesML_DownsampledSize.xy) - 1));
        valid = (packed & (1u << 6)) != 0;
    }
    return valid;
}

[numthreads(8, 8, 1)]
void Resolve(uint3 dispatchId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchId.xy;
    if (any(pixel >= uint2(AgesML_ViewSize.xy))) return;

    float3 diffuseSum = AGES_ML_INVALID_LIGHTING;
    float3 specularSum = AGES_ML_INVALID_LIGHTING;
    float weightRatioSum = 0.0;

    AgesMLSurface s = AgesMLLoadSurface(pixel);
    uint2 ds = pixel;
    bool valid = s.valid;
    if (valid) valid = AgesMLUpsampleCoord(pixel, ds);

    if (valid)
    {
        diffuseSum = 0.0;
        specularSum = 0.0;
        uint count = AgesMLSamplesPerPixel();

        uint samples[AGES_ML_MAX_SAMPLES] = { 0, 0, 0, 0 };
        uint next = AGES_ML_NO_LIGHT;
        bool anyLight = false;
        for (uint i = 0; i < AGES_ML_MAX_SAMPLES; ++i)
        {
            if (i >= count) break;
            samples[i] = _AgesMLSamples[AgesMLSampleCoord(ds, i)];
            AgesMLSample sample_ = AgesMLUnpackSample(samples[i]);
            anyLight = anyLight || sample_.lightIndex < AGES_ML_NO_LIGHT;
            if (sample_.visible) next = min(next, sample_.lightIndex);
        }
        // No light reaches this pixel: full confidence in the black result.
        if (!anyLight) weightRatioSum = float(count);

        // Each distinct visible light once, in ascending index order.
        [loop]
        for (uint iteration = 0; iteration < AGES_ML_MAX_SAMPLES; ++iteration)
        {
            if (next >= AGES_ML_NO_LIGHT) break;
            uint lightIndex = next;
            next = AGES_ML_NO_LIGHT;

            float sampleWeight = 0.0;
            uint merged = 1;
            for (uint i = 0; i < AGES_ML_MAX_SAMPLES; ++i)
            {
                if (i >= count) break;
                AgesMLSample sample_ = AgesMLUnpackSample(samples[i]);
                if (sample_.lightIndex == lightIndex)
                {
                    // Samples skipped as duplicate rays carry weight 0 and count toward the next one.
                    if (sample_.weight == 0.0)
                    {
                        ++merged;
                    }
                    else if (sample_.visible)
                    {
                        float limit = sample_.guidedAsVisible ? AgesML_Shading.x : AgesML_Shading.y;
                        sampleWeight += min(sample_.weight, limit) * float(merged);
                        if (sample_.guidedAsVisible) weightRatioSum += float(merged) / sample_.weight;
                        merged = 1;
                    }
                }
                if (sample_.visible && sample_.lightIndex > lightIndex) next = min(next, sample_.lightIndex);
            }
            sampleWeight /= float(count);
            if (sampleWeight <= 0.0 || lightIndex >= AgesML_Counts.x) continue;

            AgesMLLight light = _AgesMLLights[lightIndex];
            if ((s.layerMask & (light.flags >> AGES_ML_LIGHT_LAYER_SHIFT)) == 0) continue;
            float3 diffuse, specular;
            AgesMLEvaluateLight(s, light, diffuse, specular);
            sampleWeight *= AgesMLSmoothFalloffMask(AgesMLLuminance(diffuse + specular) * AgesML_Sampling.w, AgesML_Sampling.x);
            diffuseSum += diffuse * sampleWeight;
            specularSum += specular * sampleWeight;
        }

        weightRatioSum /= float(count);

        float3 V = -s.positionCr * rsqrt(max(dot(s.positionCr, s.positionCr), 1e-12));
        float3 diffuseFactor, specularFactor;
        AgesMLModulationFactors(s, saturate(dot(s.normal, V)), diffuseFactor, specularFactor);
        diffuseSum = diffuseSum * AgesML_Sampling.w / diffuseFactor;
        specularSum = specularSum * AgesML_Sampling.w / specularFactor;
    }

    _AgesMLDiffuse[pixel] = diffuseSum;
    _AgesMLSpecular[pixel] = specularSum;
    _AgesMLConfidence[pixel] = saturate(weightRatioSum);
}

#endif
