// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/SingleLayerWaterShading.ush (EvaluateWaterVolumeLighting)
//           Engine/Shaders/Private/ParticipatingMediaCommon.ush (SchlickPhase, IsotropicPhase)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the lighting inputs are plain arguments; lengths are metres; the scene
// behind the water comes from the camera opaque and depth textures, sampled once
// at the refracted position (no bilateral gather); only the camera-above-water
// case is here, the underwater pass has its own shader.
#ifndef AGES_WATER_VOLUME_INCLUDED
#define AGES_WATER_VOLUME_INCLUDED

float AgesWaterIsotropicPhase() { return 1.0 / (4.0 * 3.14159265359); }

// SchlickPhase with the same k as the source.
float AgesWaterSchlickPhase(float g, float cosTheta)
{
    float k = 1.55 * g - 0.55 * g * g * g;
    float t = 1.0 + k * cosTheta;
    return (1.0 - k * k) / (4.0 * 3.14159265359 * t * t);
}

struct AgesWaterMedium
{
    float3 scattering;     // 1/m
    float3 absorption;     // 1/m
    float phaseG;
    float3 colorScaleBehind;
};

struct AgesWaterVolumeResult
{
    float3 luminance;      // in-scattered light plus the attenuated scene behind
    float3 transmittance;  // from the surface to the scene behind
};

// The core of EvaluateWaterVolumeLighting for a camera above the surface.
//   volumeDepth      metres of water along the view ray
//   behindLuminance  scene colour behind the water (already refracted)
//   envBrdf          Fresnel reflectance, removed from what comes out of the water
//   refractedLight   cosine between the sun direction and the refracted view ray, for the phase function
AgesWaterVolumeResult AgesWaterEvaluateVolume(AgesWaterMedium medium, float volumeDepth, float3 behindLuminance,
    float distanceToLightSurface, float3 sunIlluminance, float3 ambientIlluminance, float sunShadow,
    float refractedLight, float3 envBrdf)
{
    float3 extinction = medium.scattering + medium.absorption;
    float3 extinctionSafe = max(extinction, 1e-5);
    float phase = AgesWaterSchlickPhase(clamp(medium.phaseG, -1.0, 1.0), refractedLight);
    float3 meanTransmittanceToLight = exp(-max(distanceToLightSurface, 0.0) * extinction);
    behindLuminance *= meanTransmittanceToLight;

    float3 sunScatter = phase * sunIlluminance;
    float3 ambScatter = AgesWaterIsotropicPhase() * ambientIlluminance;
    float3 transmittance = exp(-extinction * volumeDepth);
    float3 incoming = ambScatter + sunScatter * sunShadow;
    float3 scatterAmount = saturate(medium.scattering * (1.0 - transmittance) / extinctionSafe);
    float3 scattered = incoming * scatterAmount * (1.0 - envBrdf);

    AgesWaterVolumeResult r;
    r.luminance = scattered + transmittance * behindLuminance * medium.colorScaleBehind;
    r.transmittance = transmittance;
    return r;
}

#endif
