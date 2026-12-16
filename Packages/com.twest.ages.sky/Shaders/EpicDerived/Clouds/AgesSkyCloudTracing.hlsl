// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloud.usf (MainCommon and its helpers);
//           Engine/Shaders/Private/VolumetricCloudMaterialPixelCommon.ush (UpdateMaterialCloudParam)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: a compute kernel instead of a material pixel shader; the material is
// the AGES cloud model (one call returns conservative density and medium);
// camera-relative host positions, the layer in host units; our hashes and blue
// noise; scene depth is read from the full-resolution buffer (min and max over
// the traced reconstruction pixel in render target mode 0); the second light is a
// runtime branch; sphere hits are computed in a form that keeps precision at
// planet radius; aerial perspective with separate Rayleigh/Mie start distances
// uses one volume with the nearer start; fog comes from the fog composite (near
// the horizon optionally faded toward a level ray's fog, an AGES option);
// local lights come from the engine's hook; empty space skipping skips whole
// steps from the first sample, so it never passes the found start distance.
// Not ported: holdout, virtual shadow maps, debug views, material AO/emissive
// switches.
//
// Outputs: colour rgb = pre-exposed luminance, a = grey transmittance. Depth in
// km: x cloud front, y furthest scene, z closest scene, w furthest scene.

#ifndef AGES_SKY_CLOUD_TRACING_HLSL
#define AGES_SKY_CLOUD_TRACING_HLSL

// ---- permutations (match the UE material switches) ------------------------------

#ifndef AGES_SKY_CLOUD_MS_OCTAVES
#define AGES_SKY_CLOUD_MS_OCTAVES 2           // multiple scattering octaves, 0..2
#endif
#ifndef AGES_SKY_CLOUD_PHASE_PER_SAMPLE
#define AGES_SKY_CLOUD_PHASE_PER_SAMPLE 0     // phase from the model at every sample
#endif
#ifndef AGES_SKY_CLOUD_OVERRIDE_AO
#define AGES_SKY_CLOUD_OVERRIDE_AO 0          // sky light occlusion from the model
#endif
#ifndef AGES_SKY_CLOUD_GROUND_CONTRIBUTION
#define AGES_SKY_CLOUD_GROUND_CONTRIBUTION 1  // light bounced off the ground
#endif
#ifndef AGES_SKY_CLOUD_SHADOWMAP_SELF_SHADOW
#define AGES_SKY_CLOUD_SHADOWMAP_SELF_SHADOW 0 // self shadow from the cloud shadow maps instead of a ray march
#endif
#ifndef AGES_SKY_CLOUD_OPAQUE_SHADOW
#define AGES_SKY_CLOUD_OPAQUE_SHADOW 0        // opaque geometry shadows light 0 (ages_sky_sample_light_shadow)
#endif
#ifndef AGES_SKY_CLOUD_LOCAL_FOG
#define AGES_SKY_CLOUD_LOCAL_FOG 0            // local fog volumes over the clouds
#endif
#ifndef AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
#define AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS 0  // point and spot lights (with AGES_SKY_CLOUD_LOCAL_LIGHTS)
#endif
#ifndef AGES_SKY_CLOUD_SKIP_EMPTY_SPACE
#define AGES_SKY_CLOUD_SKIP_EMPTY_SPACE 0     // start from AgesSkyCloudStartDistance
#endif

#ifndef AGES_SKY_FOG_LOCAL_VOLUMES
#define AGES_SKY_FOG_LOCAL_VOLUMES AGES_SKY_CLOUD_LOCAL_FOG
#endif

#include "../Atmosphere/AgesSkyAtmosphereCommon.hlsl"
#include "../Atmosphere/AgesSkyFogComposite.hlsl"
#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_model.hlsl"
#include "../../../ShaderLibrary/Clouds/ages_sky_cloud_blue_noise.hlsl"
#include "AgesSkyCloudLayer.hlsl"
#include "AgesSkyCloudShadowData.hlsl"

#define AGES_SKY_CLOUD_MSCOUNT (1 + AGES_SKY_CLOUD_MS_OCTAVES)

#if AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
#include "AgesSkyCloudLocalLights.hlsl"
#endif

// ---- phase and multiple scattering ----------------------------------------------

float AgesSkyCloudPhase(float cosTheta, float g, float g2, float blend)
{
    g = clamp(g, -0.999, 0.999);
    g2 = clamp(g2, -0.999, 0.999);
    // Negated because the ray direction points away from the eye.
    float first = AgesSkyHenyeyGreensteinPhase(g, -cosTheta);
    float second = AgesSkyHenyeyGreensteinPhase(g2, -cosTheta);
    return lerp(first, second, saturate(blend));
}

// Per-octave scales of scattering, extinction and phase anisotropy.
struct AgesSkyCloudOctaves
{
    float scattering[AGES_SKY_CLOUD_MSCOUNT];
    float extinction[AGES_SKY_CLOUD_MSCOUNT];
    float phase[AGES_SKY_CLOUD_MSCOUNT];
};

AgesSkyCloudOctaves AgesSkyCloudSetupOctaves(AgesSkyCloudModelParams model)
{
    float scattering = saturate(model.msScattering);
    float extinction = saturate(model.msExtinction);
    float phase = saturate(model.msPhase);

    AgesSkyCloudOctaves octaves;
    octaves.scattering[0] = 1.0;
    octaves.extinction[0] = 1.0;
    octaves.phase[0] = 1.0;
    [unroll] for (int ms = 1; ms < AGES_SKY_CLOUD_MSCOUNT; ++ms)
    {
        octaves.scattering[ms] = octaves.scattering[ms - 1] * scattering;
        octaves.extinction[ms] = octaves.extinction[ms - 1] * extinction;
        octaves.phase[ms] = phase;
        scattering *= scattering;
        extinction *= extinction;
        phase *= phase;
    }
    return octaves;
}

void AgesSkyCloudOctavePhases(float basePhase, AgesSkyCloudOctaves octaves, out float phases[AGES_SKY_CLOUD_MSCOUNT])
{
    phases[0] = basePhase;
    [unroll] for (int ms = 1; ms < AGES_SKY_CLOUD_MSCOUNT; ++ms)
        phases[ms] = lerp(AgesSkyIsotropicPhase(), basePhase, octaves.phase[ms]);
}

// ---- shadowing toward a light ----------------------------------------------------

// Transmittance per octave from the cloud between `positionCR` and the light.
void AgesSkyCloudSelfShadow(float3 positionCR, float3 lightDirection, uint lightIndex, AgesSkyCloudLayer layer,
                            AgesSkyCloudModelParams model, AgesSkyCloudOctaves octaves,
                            inout float3 transmittance[AGES_SKY_CLOUD_MSCOUNT])
{
#if AGES_SKY_CLOUD_SHADOWMAP_SELF_SHADOW
    float4 params = AgesSky.clouds.shadow_map_params[lightIndex];
    if (params.y > 0.0)
    {
        float opticalDepth;
        if (lightIndex == 0u)
            opticalDepth = AgesSkyCloudShadowOpticalDepth(positionCR, AgesSky.clouds.shadow_map_cr_to_light_clip[0],
                                                          params.x, AgesSkyCloudShadow0);
        else
            opticalDepth = AgesSkyCloudShadowOpticalDepth(positionCR, AgesSky.clouds.shadow_map_cr_to_light_clip[1],
                                                          params.x, AgesSkyCloudShadow1);
        [unroll] for (int ms = 0; ms < AGES_SKY_CLOUD_MSCOUNT; ++ms)
            transmittance[ms] *= exp(-opticalDepth * octaves.extinction[ms]);
    }
#else
    float shadowLength = AgesSky.clouds.shadow.y;
    float lengthMeters = shadowLength * AgesSkyWorldToMeters();
    uint stepCount = uint(clamp(AgesSky.clouds.shadow.x, 1.0, 1024.0));
    float invStepCount = 1.0 / stepCount;

    float3 extinctionSum = 0.0;
    float previousNormT = 0.0;
    [loop] for (uint i = 1u; i <= stepCount; ++i)
    {
        // x^2 distribution: finer near the sample.
        float currentNormT = i * invStepCount;
        currentNormT *= currentNormT;
        float deltaNormT = currentNormT - previousNormT;
        float distance = shadowLength * (previousNormT + deltaNormT * 0.5);
        previousNormT = currentNormT;

        float3 shadowPos = positionCR + lightDirection * distance;
        float altitude;
        float heightFraction = AgesSkyCloudHeightFraction(layer, shadowPos, altitude);
        AgesSkyCloudMedium medium = AgesSkyCloudSample(shadowPos, heightFraction, model);
        if (medium.conservativeDensity <= 0.0)
            continue;
        if (heightFraction <= 0.0 || heightFraction >= 1.0)
            break; // left the layer

        extinctionSum += clamp(medium.extinction, 0.0, 65000.0) * deltaNormT;
    }

    [unroll] for (int ms = 0; ms < AGES_SKY_CLOUD_MSCOUNT; ++ms)
        transmittance[ms] *= exp(-extinctionSum * (octaves.extinction[ms] * lengthMeters));
#endif
}

// Optical depth from a sample down to the ground, over at most 5 km of cloud.
float3 AgesSkyCloudGroundOpticalDepth(float3 positionCR, float3 groundNormal, float altitudeInLayer,
                                      AgesSkyCloudLayer layer, AgesSkyCloudModelParams model)
{
    float shadowLength = min(5.0 * AgesSkyKmToWorld(), max(altitudeInLayer, 0.0));
    float lengthMeters = shadowLength * AgesSkyWorldToMeters();

    float3 opticalDepth = 0.0;
    float previousNormT = 0.0;
    [loop] for (uint i = 1u; i <= 5u; ++i)
    {
        float currentNormT = i * 0.2;
        currentNormT *= currentNormT;
        float deltaNormT = currentNormT - previousNormT;
        float distance = shadowLength * (currentNormT - 0.5 * deltaNormT);
        previousNormT = currentNormT;

        float3 samplePos = positionCR - groundNormal * distance;
        float altitude;
        float heightFraction = AgesSkyCloudHeightFraction(layer, samplePos, altitude);
        AgesSkyCloudMedium medium = AgesSkyCloudSample(samplePos, heightFraction, model);
        if (medium.conservativeDensity <= 0.0)
            continue;
        opticalDepth += clamp(medium.extinction, 0.0, 65000.0) * (lengthMeters * deltaNormT);
    }
    return opticalDepth;
}

// ---- aerial perspective and fog on the clouds -------------------------------------

// Luminance (not pre-exposed) seen through the medium between the camera and the
// cloud at `positionCR`.
float3 AgesSkyCloudApplyAerialPerspective(float3 luminance, float meanTransmittance, float2 viewportUv,
                                          float3 positionCR)
{
    float startDepthKm = AgesSky.atmosphere.ap_misc.y;
    float fadeRangeInv = 1.0 / 0.00001; // AGES-AXIS-OK: a 1 cm fade region expressed in km
    float4 fade = AgesSky.clouds.ap_fade;
    if (fade.x + fade.z > 0.0) // AGES-AXIS-OK: packed fade distances
    {
        startDepthKm = max(startDepthKm, min(fade.x, fade.z)); // AGES-AXIS-OK: packed fade distances
        fadeRangeInv = min(fade.y, fade.w);
    }

    float3 relativeKm = AgesSkyCRToPlanetKm(positionCR) - AgesSkyCameraPlanetPosKm();
    float4 ap = AgesSkyAerialPerspectiveFromVolume(viewportUv, relativeKm, startDepthKm, fadeRangeInv);
    ap.rgb *= AgesSkyOneOverPreExposure();

    float coverage = 1.0 - meanTransmittance;
    return ap.rgb * coverage + ap.a * luminance;
}

float3 AgesSkyCloudApplyFog(float3 luminance, inout float meanTransmittance, float2 viewportPixel, float3 positionCR)
{
    float4 fog = AgesSkyFogAtPosition(viewportPixel, positionCR, false); // pre-exposed
    float3 levelCR; // AGES: near the horizon, fade toward the fog of a level ray (cloudHorizonFadeDeg)
    float horizon = AgesSkyCloudHorizonWeight(positionCR, AgesSkyUp(), levelCR);
    if (horizon > 0.0)
        fog = lerp(fog, AgesSkyFogAtPosition(viewportPixel, levelCR, false), horizon);
    fog.rgb *= AgesSkyOneOverPreExposure();
    float4 cloud = AgesSkyCloudFogOver(float4(luminance, meanTransmittance), fog, horizon);
    meanTransmittance = cloud.a;
    return cloud.rgb;
}

// ---- the ray march ----------------------------------------------------------------

// AGES: the far end of the layer. A view ray whose layer entry is past
// tracingStartMaxDistance traces no cloud at all, so from a high camera the cloud field
// ended in a hard line just above the horizon, and the clouds just short of it are seen
// so edge-on that each trace pixel spans kilometres of noise: a band of specks. Fade the
// clouds out over the last half of the range instead (opacity and light together, so a
// faded cloud leaves the sky behind it), and skip the march where nothing is left.
// Runtime/SkyCloudHorizon.cs mirrors this for the tests.
#define AGES_SKY_CLOUD_FAR_FADE_START 0.5

float AgesSkyCloudFarFade(float entryDistance, float startMaxDistance)
{
    float fadeStart = startMaxDistance * AGES_SKY_CLOUD_FAR_FADE_START;
    return startMaxDistance > 0.0 ? 1.0 - smoothstep(fadeStart, startMaxDistance, entryDistance) : 1.0;
}

struct AgesSkyCloudRay
{
    float3 originCR;
    float3 direction;
    float2 viewportPixel;       // where the ray crosses the screen, pixels
    float2 viewportUv;
    float furthestSceneDistance; // host units along the ray
    float closestSceneDistance;
    bool testSceneDistance;     // stop at the furthest scene distance
    float stepOffset;           // 0..1 of a step
    float startDistance;        // from the camera, nothing nearer; 0 if unknown
};

struct AgesSkyCloudRayResult
{
    float4 color;
    float4 closestColor; // only the cloud in front of closestSceneDistance
    float4 depthKm;
};

// Single-return wrapper: the body below returns early through the out parameter.
void AgesSkyCloudMarchBody(AgesSkyCloudRay ray, inout AgesSkyCloudRayResult result)
{
    result.color = float4(0.0, 0.0, 0.0, 1.0);
    result.closestColor = float4(0.0, 0.0, 0.0, 1.0);
    result.depthKm = AGES_SKY_CLOUD_MAX_DEPTH_KM;

    AgesSkyCloudLayer layer = AgesSkyCloudGetLayer();
    if (!layer.enabled)
        return;

    const float worldToKm = AgesSkyWorldToKm();
    const float kmToWorld = AgesSkyKmToWorld();
    const uint cloudFlags = AgesSky.clouds.features.x;

    // ---- start and end of the march inside the layer ----

    float3 originKm = (ray.originCR - layer.centerCR) * worldToKm;
    float2 tTop2 = -1.0;
    float2 tBottom2 = -1.0;
    float tMin, tMax;
    if (!AgesSkyCloudRaySphere(originKm, ray.direction, layer.topRadius * worldToKm, tTop2))
        return;
    if (AgesSkyCloudRaySphere(originKm, ray.direction, layer.bottomRadius * worldToKm, tBottom2))
    {
        // Both intersections in front: the closest, otherwise the furthest.
        float tempTop = all(tTop2 > 0.0) ? min(tTop2.x, tTop2.y) : max(tTop2.x, tTop2.y);
        float tempBottom = all(tBottom2 > 0.0) ? min(tBottom2.x, tBottom2.y) : max(tBottom2.x, tBottom2.y);
        // Looking at the bottom of the layer: start from the camera or the top.
        if (all(tBottom2 > 0.0))
            tempTop = max(0.0, min(tTop2.x, tTop2.y));
        tMin = min(tempBottom, tempTop);
        tMax = max(tempBottom, tempTop);
    }
    else
    {
        tMin = tTop2.x;
        tMax = tTop2.y;
    }
    tMin = max(0.0, tMin) * kmToWorld;
    tMax = max(0.0, tMax) * kmToWorld;

    if (tMax <= tMin || tMin > AgesSky.clouds.tracing.y)
        return;
    const float farFade = AgesSkyCloudFarFade(tMin, AgesSky.clouds.tracing.y);
    if (farFade <= 0.0)
        return;

    // ---- the scene ----

    float closestSceneKm = min(ray.closestSceneDistance * worldToKm, AGES_SKY_CLOUD_MAX_DEPTH_KM);
    float furthestSceneKm = min(ray.furthestSceneDistance * worldToKm, AGES_SKY_CLOUD_MAX_DEPTH_KM);
    result.depthKm = float4(furthestSceneKm, furthestSceneKm, closestSceneKm, furthestSceneKm);
    float sceneDistance = furthestSceneKm * kmToWorld;
    float closestDistance = closestSceneKm * kmToWorld;

    if (ray.testSceneDistance)
    {
        if (sceneDistance < tMin)
            return;
        tMax = min(tMax, sceneDistance);
    }

    float tracingMaxDistance = AgesSky.clouds.tracing.z; // AGES-AXIS-OK: packed distance
    if (AgesSky.clouds.tracing.w == 0.0)
    {
        // Distance after the layer entry point.
        tMax = tMin + min(tracingMaxDistance, tMax - tMin);
    }
    else
    {
        // Distance from the camera.
        tMin = min(tracingMaxDistance, tMin);
        float maxBottom = max(tBottom2.x, tBottom2.y) * kmToWorld;
        if (all(tBottom2 > 0.0) && maxBottom <= tracingMaxDistance)
        {
            // Leave the bottom of the layer and come back into it.
            tMax = min(tracingMaxDistance, max(tTop2.x, tTop2.y) * kmToWorld);
            tMax = min(tMax, sceneDistance);
        }
        else
        {
            tMax = min(tMax, tracingMaxDistance);
        }
        if (tMax - tMin <= 0.0)
            return;
    }

    tMin = max(tMin, AgesSky.clouds.tracing.x);
    tMax = max(tMin, tMax);

    float4 samples = AgesSky.clouds.samples;
    uint evaluatedStepCount = uint(max(samples.y, samples.z * saturate((tMax - tMin) * samples.w))); // AGES-AXIS-OK: packed sample counts
    evaluatedStepCount = max(evaluatedStepCount, 1u);
    float stepT = (tMax - tMin) / evaluatedStepCount; // host units
    float dtMeters = stepT * AgesSkyWorldToMeters();
    uint stepCount = min(evaluatedStepCount, uint(clamp(samples.x, 1.0, 65536.0)));

    // ---- lights ----

    AgesSkyCloudModelParams model = AgesSkyCloudParams();
    const bool perSampleTransmittance =
        (AgesSky.clouds.features.y & AGES_SKY_CLOUDS_PER_SAMPLE_LIGHT_TRANSMITTANCE) != 0u &&
        AgesSky.atmosphere.radii.w > 0.0;
    const bool atmosphericLights = (cloudFlags & AGES_SKY_CLOUD_ATMOSPHERIC_LIGHTS) != 0u;
    const bool light1Enabled = AgesSky.lights.illuminance_outer_space[1].w > 0.0;

    float3 lightDirection[2];
    float3 illuminance[2];
    float3 illuminanceFinal[2];
    [unroll] for (uint l = 0u; l < 2u; ++l)
    {
        lightDirection[l] = AgesSky.lights.direction[l].xyz;
        illuminance[l] = AgesSky.lights.illuminance_outer_space[l].w > 0.0
            ? AgesSky.lights.illuminance_outer_space[l].rgb : 0.0;
        if (!perSampleTransmittance)
            illuminance[l] *= AgesSky.lights.ground_transmittance[l].rgb;
        illuminanceFinal[l] = atmosphericLights
            ? illuminance[l] * AgesSky.clouds.scattered_luminance_scale[l].rgb : 0.0;
    }

    float3 distantSkyLight = 0.0;
    if (cloudFlags & AGES_SKY_CLOUD_DISTANT_SKY_LIGHT)
    {
        if (AgesSky.atmosphere.radii.w > 0.0)
        {
            distantSkyLight = AgesSkyDistantSkyLightLuminance();
        }
        else
        {
            AgesSkyLightSH sh = ages_sky_sky_light_sh();
            distantSkyLight = float3(sh.r.w, sh.g.w, sh.b.w);
        }
    }

    AgesSkyCloudOctaves octaves = AgesSkyCloudSetupOctaves(model);
    float cosTheta0 = dot(lightDirection[0], ray.direction);
    float cosTheta1 = dot(lightDirection[1], ray.direction);
    float phase0[AGES_SKY_CLOUD_MSCOUNT];
    float phase1[AGES_SKY_CLOUD_MSCOUNT];
#if !AGES_SKY_CLOUD_PHASE_PER_SAMPLE
    AgesSkyCloudOctavePhases(AgesSkyCloudPhase(cosTheta0, model.phaseG, model.phaseG2, model.phaseBlend), octaves, phase0);
    AgesSkyCloudOctavePhases(AgesSkyCloudPhase(cosTheta1, model.phaseG, model.phaseG2, model.phaseBlend), octaves, phase1);
#endif

    // ---- march ----

    float3 luminance = 0.0;
    float3 transmittanceToView = 1.0;
    float apWeightedSum = 0.0;
    float apWeightsSum = 0.0;
    float3 closestLuminance = 0.0;
    float3 closestTransmittanceToView = 1.0;
    float closestApWeightedSum = 0.0;
    float closestApWeightsSum = 0.0;

    float t = tMin + ray.stepOffset * stepT;
#if AGES_SKY_CLOUD_SKIP_EMPTY_SPACE
    const float stepOnZeroDensity = 1.0; // a fixed step keeps samples aligned between tiles
#else
    const float stepOnZeroDensity = max(AgesSky.clouds.shadow.w, 1.0);
#endif
    const float stopTransmittance = AgesSky.clouds.shadow.z; // AGES-AXIS-OK: packed threshold
#if AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
    // Not in the sky capture, as the original.
    const bool sampleLocalLights = (cloudFlags & AGES_SKY_CLOUD_LOCAL_LIGHTS) != 0u &&
                                   AgesSky.view.frame.w != AGES_SKY_VIEW_SKY_CAPTURE;
#endif

    uint i = AgesSkyCloudSkipSteps(ray.startDistance, t, stepT);
    // A view ray can cover tens of kilometres. Its usual first step may skip
    // an entire low skirt. Refine only the interval crossing the local lowering,
    // leaving the sample locations and optical depths of the distant layer intact.
    uint localBegin = stepCount, localEnd = stepCount;
    float localStep = stepT;
    if (AgesSkyCloudLocalA.w > 0.0 && stepT > 0.008 * kmToWorld)
    {
        float3 delta = AgesSkyCloudLocalA.xyz - (AgesSkyCameraPosition() + ray.originCR);
        float centre = dot(delta, ray.direction);
        float3 lateral = delta - centre * ray.direction;
        float radius = AgesSkyCloudLocalB.x;
        float chord2 = radius * radius - dot(lateral, lateral);
        if (chord2 > 0.0)
        {
            float halfChord = sqrt(chord2);
            uint first = uint(clamp(floor((centre - halfChord - tMin) / stepT), 0.0, float(stepCount)));
            uint last = uint(clamp(ceil((centre + halfChord - tMin) / stepT), 0.0, float(stepCount)));
            if (last > first)
            {
                uint count = last - first;
                float span = float(count) * stepT;
                uint refined = min(count + 64u, uint(ceil(span / (0.008 * kmToWorld))));
                localBegin = first;
                localEnd = first + refined;
                localStep = span / float(refined);
                stepCount += refined - count;
                i = min(i, first);
            }
        }
    }
    t += i * stepT;
    [loop] while (i < stepCount)
    {
        bool fine = i >= localBegin && i < localEnd;
        float stride = fine ? localStep : stepT;
        if (i == localBegin)
            t = tMin + float(localBegin) * stepT + ray.stepOffset * localStep;
        if (i == localEnd)
            t += ray.stepOffset * (stepT - localStep);
        dtMeters = stride * AgesSkyWorldToMeters();
        float3 samplePos = ray.originCR + t * ray.direction;
        bool contributesToClosest = t <= closestDistance;

        float altitudeInLayer;
        float heightFraction = AgesSkyCloudHeightFraction(layer, samplePos, altitudeInLayer);
        AgesSkyCloudMedium medium = AgesSkyCloudSample(samplePos, heightFraction, model);

        if (medium.conservativeDensity <= 0.0)
        {
            uint skip = fine ? 1u : uint(stepOnZeroDensity);
            if (i < localBegin) skip = min(skip, localBegin - i);
            i += skip;
            t += float(skip) * stride;
            continue;
        }
        if (heightFraction <= 0.0 || heightFraction >= 1.0)
        {
            // Outside the layer the model is ignored whatever it returns.
            ++i;
            t += stride;
            continue;
        }

        float3 extinction = clamp(medium.extinction, 0.0, 65000.0);
        float3 emissive = clamp(medium.emissive, 0.0, 65000.0);
        float3 albedo = saturate(medium.albedo);

        float3 atmosphereTransmittance0 = 1.0;
        float3 atmosphereTransmittance1 = 1.0;
        if (perSampleTransmittance)
        {
            float3 planetPosKm = AgesSkyCRToPlanetKm(samplePos);
            atmosphereTransmittance0 = AgesSkyAtmosphereTransmittance(planetPosKm, lightDirection[0]);
            if (light1Enabled)
                atmosphereTransmittance1 = AgesSkyAtmosphereTransmittance(planetPosKm, lightDirection[1]);
        }

        float3 distantLight = distantSkyLight;
#if AGES_SKY_CLOUD_OVERRIDE_AO
        distantLight *= medium.ambientOcclusion;
#else
        // Darker toward the bottom of the layer.
        distantLight *= saturate(AgesSky.clouds.ground_albedo.w + heightFraction);
#endif

        float3 scatteringOctave[AGES_SKY_CLOUD_MSCOUNT];
        float3 extinctionOctave[AGES_SKY_CLOUD_MSCOUNT];
        float3 toLight0[AGES_SKY_CLOUD_MSCOUNT];
        float3 toLight1[AGES_SKY_CLOUD_MSCOUNT];
        [unroll] for (int o = 0; o < AGES_SKY_CLOUD_MSCOUNT; ++o)
        {
            scatteringOctave[o] = albedo * extinction * octaves.scattering[o];
            extinctionOctave[o] = extinction * octaves.extinction[o];
            toLight0[o] = atmosphereTransmittance0;
            toLight1[o] = atmosphereTransmittance1;
        }

#if AGES_SKY_CLOUD_PHASE_PER_SAMPLE
        AgesSkyCloudOctavePhases(AgesSkyCloudPhase(cosTheta0, medium.phaseG, medium.phaseG2, medium.phaseBlend), octaves, phase0);
        AgesSkyCloudOctavePhases(AgesSkyCloudPhase(cosTheta1, medium.phaseG, medium.phaseG2, medium.phaseBlend), octaves, phase1);
#endif

        // Lighting only where something scatters.
        if (any(scatteringOctave[0] > 0.0))
        {
#if AGES_SKY_CLOUD_GROUND_CONTRIBUTION
            float maxTransmittance = max(transmittanceToView.r, max(transmittanceToView.g, transmittanceToView.b));
            if (maxTransmittance > 0.01)
            {
                float3 groundNormal = normalize(samplePos - layer.centerCR);
                float3 groundOpticalDepth =
                    AgesSkyCloudGroundOpticalDepth(samplePos, groundNormal, altitudeInLayer, layer, model);

                // A Lambert ground lighting the lower hemisphere uniformly.
                float3 groundTransfer = saturate(dot(lightDirection[0], groundNormal)) *
                    (AgesSky.clouds.ground_albedo.rgb / AGES_SKY_PI) * (2.0 * AGES_SKY_PI * AgesSkyIsotropicPhase());
                float3 groundLight = (atmosphereTransmittance0 * illuminance[0] +
                                      atmosphereTransmittance1 * illuminance[1]) * groundTransfer;
                distantLight += groundLight * exp(-groundOpticalDepth);
            }
#endif

#if AGES_SKY_CLOUD_OPAQUE_SHADOW
            {
                float opaqueShadow = ages_sky_sample_light_shadow(samplePos, 0u);
                [unroll] for (int s = 0; s < AGES_SKY_CLOUD_MSCOUNT; ++s)
                    toLight0[s] *= opaqueShadow;
            }
#endif

            AgesSkyCloudSelfShadow(samplePos, lightDirection[0], 0u, layer, model, octaves, toLight0);
            if (light1Enabled)
                AgesSkyCloudSelfShadow(samplePos, lightDirection[1], 1u, layer, model, octaves, toLight1);
        }

#if AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
        float3 localLight[AGES_SKY_CLOUD_MSCOUNT];
        [unroll] for (int l = 0; l < AGES_SKY_CLOUD_MSCOUNT; ++l)
            localLight[l] = 0.0;
        if (sampleLocalLights && any(scatteringOctave[0] > 0.0))
            AgesSkyCloudLocalLighting(samplePos, ray.viewportPixel, layer, model, octaves.extinction, localLight);
#endif

        // Mean depth, weighted by visibility, for aerial perspective and reprojection.
        if (any(extinction > 0.0))
        {
            float weight = min(transmittanceToView.r, min(transmittanceToView.g, transmittanceToView.b));
            apWeightedSum += t * weight;
            apWeightsSum += weight;
            closestApWeightedSum += contributesToClosest ? t * weight : 0.0;
            closestApWeightsSum += contributesToClosest ? weight : 0.0;
        }

        // Highest octave first: octave 0 updates the view transmittance.
        [unroll] for (int ms = AGES_SKY_CLOUD_MSCOUNT - 1; ms >= 0; --ms)
        {
            float3 sunSky = toLight0[ms] * illuminanceFinal[0] * phase0[ms];
            if (light1Enabled)
                sunSky += toLight1[ms] * illuminanceFinal[1] * phase1[ms];
            if (ms == 0)
                sunSky += distantLight;
#if AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS
            sunSky += localLight[ms];
#endif

            // Emissive is luminance per metre.
            float3 scattered = sunSky * scatteringOctave[ms] + emissive;

            // Hillaire, "Physically Based and Unified Volumetric Rendering in Frostbite", slide 28.
            float3 safeExtinction = max(0.000001, extinctionOctave[ms]);
            float3 segmentTransmittance = exp(-safeExtinction * dtMeters);
            float3 integral = (scattered - scattered * segmentTransmittance) / safeExtinction;
            float3 contribution = transmittanceToView * integral;
            luminance += contribution;
            closestLuminance += contributesToClosest ? contribution : 0.0;

            if (ms == 0)
            {
                transmittanceToView *= segmentTransmittance;
                closestTransmittanceToView *= closestDistance > t ? segmentTransmittance : 1.0;
            }
        }

        if (all(transmittanceToView < stopTransmittance))
            break;

        ++i;
        t += stride;
    }

    // ---- aerial perspective, fog, outputs ----

    const bool apEnabled = (cloudFlags & AGES_SKY_CLOUD_AERIAL_PERSPECTIVE) != 0u && AgesSky.atmosphere.radii.w > 0.0;
    const bool fogHere = (cloudFlags & AGES_SKY_CLOUD_APPLY_FOG_LATE) == 0u; // otherwise applied when composing
    const bool fogAllPixels = (cloudFlags & AGES_SKY_CLOUD_APPLY_FOG_ALL_PIXELS) != 0u;

    float meanTransmittance = dot(transmittanceToView, 1.0 / 3.0);
    float tAP = apWeightsSum == 0.0 ? tMax : apWeightedSum / max(0.0000000001, apWeightsSum);
    if (fogAllPixels || apWeightsSum > 0.0)
    {
        float3 position = ray.originCR + tAP * ray.direction;
        if (apEnabled)
            luminance = AgesSkyCloudApplyAerialPerspective(luminance, meanTransmittance, ray.viewportUv, position);
        if (fogHere)
            luminance = AgesSkyCloudApplyFog(luminance, meanTransmittance, ray.viewportPixel, position);
    }

    float closestMeanTransmittance = dot(closestTransmittanceToView, 1.0 / 3.0);
    float closestTAP = closestApWeightsSum == 0.0 ? tMax
        : closestApWeightedSum / max(0.0000000001, closestApWeightsSum);
    if (fogAllPixels || closestApWeightsSum > 0.0)
    {
        float3 position = ray.originCR + closestTAP * ray.direction;
        if (apEnabled)
            closestLuminance = AgesSkyCloudApplyAerialPerspective(closestLuminance, closestMeanTransmittance,
                                                                  ray.viewportUv, position);
        if (fogHere)
            closestLuminance = AgesSkyCloudApplyFog(closestLuminance, closestMeanTransmittance,
                                                    ray.viewportPixel, position);
    }

    // Fade the far end of the layer (light and opacity alike, after its haze and fog).
    luminance *= farFade;
    closestLuminance *= farFade;
    meanTransmittance = 1.0 - farFade * (1.0 - meanTransmittance);
    closestMeanTransmittance = 1.0 - farFade * (1.0 - closestMeanTransmittance);

    float grayTransmittance = meanTransmittance < stopTransmittance ? 0.0 : meanTransmittance;
    float closestGrayTransmittance = closestMeanTransmittance < stopTransmittance ? 0.0 : closestMeanTransmittance;
    result.color = float4(luminance * AgesSkyPreExposure(), grayTransmittance);
    result.closestColor = float4(closestLuminance * AgesSkyPreExposure(), closestGrayTransmittance);
    result.depthKm.x = min((grayTransmittance > 0.99 ? tMax : tAP) * worldToKm, AGES_SKY_CLOUD_MAX_DEPTH_KM);
    return;
}

AgesSkyCloudRayResult AgesSkyCloudMarch(AgesSkyCloudRay ray)
{
    AgesSkyCloudRayResult result = (AgesSkyCloudRayResult)0;
    AgesSkyCloudMarchBody(ray, result);
    return result;
}


// ---- the trace kernel --------------------------------------------------------------

// Dispatch over clouds.trace_size. Binds AgesSkyCloudTraceUav, ...SecondaryUav,
// ...DepthUav (all three), the noise textures, AgesSkyBlueNoise, scene depth and
// whatever the atmosphere and fog lookups read.
[numthreads(8, 8, 1)]
void AgesSkyCloudTraceCS(uint3 id : SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= AgesSky.clouds.trace_size.xy))
        return;

    uint mode = AgesSky.clouds.render.x;
    uint traceDownsample = max(AgesSky.clouds.tracing_pixel.z, 1u); // AGES-AXIS-OK: downsample factor
    uint reconstructDownsample = max(AgesSky.clouds.tracing_pixel.w, 1u);

    // The viewport position this trace texel stands for. Modes 0 and 2 visit one
    // reconstruction pixel of the block per frame; modes 1 and 3 take the centre.
    float2 fullResPixel;
    uint2 reconstructPixel = id.xy;
    if (mode == 0u || mode == 2u)
    {
        reconstructPixel = id.xy * traceDownsample + AgesSky.clouds.tracing_pixel.xy;
        fullResPixel = (reconstructPixel + 0.5) * reconstructDownsample;
    }
    else
    {
        fullResPixel = (id.xy + 0.5) * float(traceDownsample * reconstructDownsample);
    }

    float2 viewportSize = AgesSky.view.viewport.xy;
    float2 viewportUv = AgesSkyPixelToViewportUv(fullResPixel);

    AgesSkyCloudRay ray;
    ray.viewportPixel = fullResPixel;
    ray.viewportUv = viewportUv;
    AgesSkyCloudViewRay(viewportUv, ray.originCR, ray.direction);

    // Scene depth under the traced pixel.
    int2 maxPixel = int2(viewportSize) - 1;
    float nearestRaw = AgesSkyFarRawDepth();
    float furthestRaw = AgesSkyNearRawDepth();
    if (mode == 0u)
    {
        [loop] for (uint y = 0u; y < reconstructDownsample; ++y)
        {
            [loop] for (uint x = 0u; x < reconstructDownsample; ++x)
            {
                int2 pixel = min(int2(reconstructPixel * reconstructDownsample + uint2(x, y)), maxPixel);
                float raw = AGES_SKY_LOAD_SCENE_DEPTH(pixel);
                nearestRaw = AgesSkyCloserDepth(nearestRaw, raw);
                furthestRaw = AgesSkyFurtherDepth(furthestRaw, raw);
            }
        }
    }
    else
    {
        nearestRaw = furthestRaw = AGES_SKY_LOAD_SCENE_DEPTH(min(int2(fullResPixel), maxPixel));
    }
    ray.closestSceneDistance = AgesSkyCloudSceneDistance(viewportUv, nearestRaw, ray.originCR);
    ray.furthestSceneDistance = AgesSkyCloudSceneDistance(viewportUv, furthestRaw, ray.originCR);
    ray.testSceneDistance = mode != 2u; // mode 2 composes with a depth test instead

    // Jitter the first sample, except in captures, which keep no history.
    ray.stepOffset = 0.5;
    if (AgesSky.view.frame.w == AGES_SKY_VIEW_MAIN)
    {
        uint2 noisePixel = id.xy * traceDownsample * reconstructDownsample;
        ray.stepOffset = AgesSkyCloudBlueNoise(noisePixel, AgesSky.clouds.render.z); // AGES-AXIS-OK: noise frame index
    }

    ray.startDistance = 0.0;
#if AGES_SKY_CLOUD_SKIP_EMPTY_SPACE
    // Game views only: captures are traced in full, as the original.
    if ((AgesSky.clouds.features.x & AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING) != 0u &&
        AgesSky.view.frame.w == AGES_SKY_VIEW_MAIN)
    {
        int2 startSize;
        AgesSkyCloudStartDistance.GetDimensions(startSize.x, startSize.y);
        int2 texel = clamp(int2(viewportUv * startSize), 0, startSize - 1);
        ray.startDistance = AGES_SKY_LOAD(AgesSkyCloudStartDistance, int3(texel, 0)).x * AgesSkyKmToWorld();
    }
#endif

    AgesSkyCloudRayResult result = AgesSkyCloudMarch(ray);
    AgesSkyCloudTraceUav[id.xy] = result.color;
    AgesSkyCloudTraceSecondaryUav[id.xy] = mode == 0u ? result.closestColor : result.color;
    AgesSkyCloudTraceDepthUav[id.xy] = result.depthKm;
}

// AGES-VARIANT AGES_SKY_CLOUD_MS_OCTAVES=0 AGES_SKY_CLOUD_GROUND_CONTRIBUTION=0
// AGES-VARIANT AGES_SKY_CLOUD_PHASE_PER_SAMPLE=1 AGES_SKY_CLOUD_OVERRIDE_AO=1 AGES_SKY_CLOUD_OPAQUE_SHADOW=1
// AGES-VARIANT AGES_SKY_CLOUD_SHADOWMAP_SELF_SHADOW=1 AGES_SKY_CLOUD_LOCAL_FOG=1
// AGES-VARIANT AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS=1 AGES_SKY_CLOUD_SKIP_EMPTY_SPACE=1
// AGES-VARIANT AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS=1 AGES_SKY_CLOUD_MS_OCTAVES=0

#endif
