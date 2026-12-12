// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/ParticipatingMediaCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: only the phase functions and the transmittance/extinction helpers
// are ported; the material-model "simple volume" albedo code is not used here.

#ifndef AGES_SKY_PARTICIPATING_MEDIA_HLSL
#define AGES_SKY_PARTICIPATING_MEDIA_HLSL

#include "AgesSkyEpicCommon.hlsl"

#define AGES_SKY_MEDIA_MIN_MFP 0.000000000001
#define AGES_SKY_MEDIA_MIN_EXTINCTION 0.000000000001
#define AGES_SKY_MEDIA_MIN_TRANSMITTANCE 0.000000000001

float AgesSkyIsotropicPhase()
{
    return 1.0 / (4.0 * AGES_SKY_PI);
}

// PBRT sign convention: pass -dot(toLight, viewDirectionFromEye) for a forward lobe.
float AgesSkyHenyeyGreensteinPhase(float g, float cosTheta)
{
    float numer = 1.0 - g * g;
    float denom = 1.0 + g * g + 2.0 * g * cosTheta;
    return numer / (4.0 * AGES_SKY_PI * denom * sqrt(denom));
}

float AgesSkyRayleighPhase(float cosTheta)
{
    float factor = 3.0 / (16.0 * AGES_SKY_PI);
    return factor * (1.0 + cosTheta * cosTheta);
}

// Schlick's approximation of Henyey-Greenstein.
float AgesSkySchlickPhaseFromK(float k, float cosTheta)
{
    float f = 1.0 + k * cosTheta;
    return (1.0 - k * k) / (4.0 * AGES_SKY_PI * f * f);
}

float AgesSkySchlickPhase(float g, float cosTheta)
{
    float k = 1.55 * g - 0.55 * g * g * g;
    return AgesSkySchlickPhaseFromK(k, cosTheta);
}

float3 AgesSkyTransmittanceToExtinction(float3 transmittanceColor, float thickness)
{
    return -log(clamp(transmittanceColor, AGES_SKY_MEDIA_MIN_TRANSMITTANCE, 1.0)) / max(AGES_SKY_MEDIA_MIN_MFP, thickness);
}

float3 AgesSkyTransmittanceToMeanFreePath(float3 transmittanceColor, float thickness)
{
    return 1.0 / max(AGES_SKY_MEDIA_MIN_EXTINCTION, AgesSkyTransmittanceToExtinction(transmittanceColor, thickness));
}

float3 AgesSkyExtinctionToTransmittance(float3 extinction, float thickness)
{
    return exp(-extinction * thickness);
}

#endif
