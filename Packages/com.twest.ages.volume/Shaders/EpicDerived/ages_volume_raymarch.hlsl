// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesRayMarchingUtils.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Source: Engine/Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesRayMarchingUtils.ush
//   (RayMarchTransmittance, RayMarchSingleScattering).
// Changes: marches in mip 0 voxel space with t in world units; per-instance
// records instead of material evaluation; fog, shadow maps, hardware ray
// tracing, derivatives and stochastic filtering removed; the end threshold is the
// quality's minimum transmittance; Henyey-Greenstein phase and several lights.
// The first-significant-ray-parameter output (AgesFirstSignificantT) is our addition.
//
// The includer provides AgesSampleMedium, AgesDirectInscattering.
#ifndef AGES_VOLUME_RAYMARCH_HLSL
#define AGES_VOLUME_RAYMARCH_HLSL

float AgesRayMarchTransmittance(AgesVolumeInstance v, float3 origin, float3 direction, float tMin, float tMax,
    float stepSize, uint maxSteps, float minTransmittance)
{
    const float span = tMax - tMin;
    if (span <= 0.0 || maxSteps == 0u)
        return 1.0;
    const uint stepCount = min(uint(ceil(span / stepSize)), maxSteps);
    stepSize = span / float(stepCount);
    float transmittance = 1.0;
    for (uint stepIndex = 0; stepIndex < stepCount; ++stepIndex)
    {
        const float hitT = tMin + stepSize * (0.5 + stepIndex);
        const AgesMedium medium = AgesSampleMedium(v, origin + direction * hitT);
        transmittance *= exp(-medium.extinction * stepSize);
        if (transmittance <= minTransmittance)
            return 0.0;
    }
    return transmittance;
}

// AGES addition: the ray parameter where the transmittance first drops below 0.85 (0 if it never does).
// The temporal resolve uses it as the depth of the smoke when it reprojects the history.
static float AgesFirstSignificantT;

void AgesRayMarchSingleScattering(AgesVolumeInstance v, float3 origin, float3 direction,
    float tMin, float tMax, float stepSize, float jitter, uint maxSteps, float minTransmittance,
    inout float3 radiance, inout float transmittance)
{
    const float span = tMax - tMin;
    if (span <= 0.0)
        return;
    uint stepCount = uint(ceil(span / stepSize));
    if (stepCount > maxSteps)
    {
        stepCount = maxSteps;
        stepSize = span / float(stepCount);
    }
    const float jitterSize = stepSize * jitter;
    float currentStep = stepSize;
    for (uint stepIndex = 0; stepIndex < stepCount; ++stepIndex)
    {
        const float hitT = tMin + stepSize * (jitter + stepIndex);
        // Correct the final step size.
        if (stepIndex == stepCount - 1u)
            currentStep = max(tMax - (hitT - jitterSize), 0.0);

        const float3 voxelPos = origin + direction * min(hitT, tMax);
        const AgesMedium medium = AgesSampleMedium(v, voxelPos);
        radiance += medium.emission * currentStep * transmittance;

        if (medium.extinction > 0.0)
        {
            if (any(medium.albedo > 0.0))
            {
                const float3 inscattering = AgesDirectInscattering(v, voxelPos);
                radiance += inscattering * medium.albedo * medium.extinction * transmittance * currentStep;
            }
            transmittance *= exp(-medium.extinction * currentStep);
            if (AgesFirstSignificantT <= 0.0 && transmittance < 0.85)
                AgesFirstSignificantT = min(hitT, tMax);
        }

        if (transmittance <= minTransmittance)
        {
            transmittance = 0.0;
            break;
        }
    }
}

#endif
