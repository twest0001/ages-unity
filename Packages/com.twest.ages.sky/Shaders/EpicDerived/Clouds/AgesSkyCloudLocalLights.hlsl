// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloud.usf (CLOUD_SAMPLE_LOCAL_LIGHTS)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the light list, culling, falloff, cone and opaque shadows come from
// the engine's hook (AgesSkyLocalLight) instead of the forward light grid; the
// AGES cloud model.

#ifndef AGES_SKY_CLOUD_LOCAL_LIGHTS_HLSL
#define AGES_SKY_CLOUD_LOCAL_LIGHTS_HLSL

#include "../Atmosphere/AgesSkyParticipatingMedia.hlsl"
#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_model.hlsl"
#include "AgesSkyCloudLayer.hlsl"

#ifndef AGES_SKY_CLOUD_MS_OCTAVES
#define AGES_SKY_CLOUD_MS_OCTAVES 2
#endif
#ifndef AGES_SKY_CLOUD_MSCOUNT
#define AGES_SKY_CLOUD_MSCOUNT (1 + AGES_SKY_CLOUD_MS_OCTAVES)
#endif

// Light from the local lights scattered at one sample, per multiple scattering
// octave, not yet multiplied by the scattering coefficient. extinctionScale is
// each octave's share of the extinction. clouds.features.z samples of the cloud
// are taken toward each light.
void AgesSkyCloudLocalLighting(float3 positionCR, float2 viewportPixel, AgesSkyCloudLayer layer,
                               AgesSkyCloudModelParams model, float extinctionScale[AGES_SKY_CLOUD_MSCOUNT],
                               out float3 scattered[AGES_SKY_CLOUD_MSCOUNT])
{
    [unroll] for (int clear = 0; clear < AGES_SKY_CLOUD_MSCOUNT; ++clear)
        scattered[clear] = 0.0;

    float oneCentimetre = 0.01 * AgesSkyMetersToWorld();
    AgesSkyLocalLightQuery query;
    query.positionCR = positionCR;
    query.pixelPos = viewportPixel;
    query.distanceBiasSqr = oneCentimetre * oneCentimetre;
    query.softFadeDistance = 0.0;

    uint shadowSteps = AgesSky.clouds.features.z; // AGES-AXIS-OK: packed sample count
    uint lightCount = ages_sky_local_light_count(query);
    [loop] for (uint i = 0u; i < lightCount; ++i)
    {
        AgesSkyLocalLight light = ages_sky_local_light(query, i);
        if (!any(light.illuminance > 0.0))
            continue; // not reaching this sample: no shadow march

        float3 extinctionSum = 0.0;
        float stepMeters = 0.0;
        if (shadowSteps > 0u)
        {
            float shadowLength = max(ages_sky_local_light_distance(query, i), 0.0);
            stepMeters = shadowLength * AgesSkyWorldToMeters() / shadowSteps;
            [loop] for (uint s = 0u; s < shadowSteps; ++s)
            {
                float3 shadowPos = positionCR + light.directionToLight * (shadowLength * ((s + 0.5) / shadowSteps));
                float altitude;
                float heightFraction = AgesSkyCloudHeightFraction(layer, shadowPos, altitude);
                if (heightFraction <= 0.0 || heightFraction >= 1.0)
                    continue; // outside the layer
                AgesSkyCloudMedium medium = AgesSkyCloudSample(shadowPos, heightFraction, model);
                if (medium.conservativeDensity > 0.0)
                    extinctionSum += clamp(medium.extinction, 0.0, 65000.0);
            }
        }

        [unroll] for (int ms = 0; ms < AGES_SKY_CLOUD_MSCOUNT; ++ms)
        {
            // An isotropic phase, as the original.
            scattered[ms] += light.illuminance * AgesSkyIsotropicPhase() *
                             exp(-extinctionSum * (extinctionScale[ms] * stepMeters));
        }
    }
}

#endif
