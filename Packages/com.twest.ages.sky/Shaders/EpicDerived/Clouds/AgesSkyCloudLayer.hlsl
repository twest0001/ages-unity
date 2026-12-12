// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VolumetricCloudMaterialPixelCommon.ush (FCloudLayerParameters,
//             cloud sample altitude);
//           Engine/Shaders/Private/VolumetricCloud.usf (ray against the layer spheres, scene depth)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: the layer in host units from the constant block; a ray/sphere form
// that keeps precision at planet radius.

#ifndef AGES_SKY_CLOUD_LAYER_HLSL
#define AGES_SKY_CLOUD_LAYER_HLSL

#include "../../../ShaderLibrary/ages_sky_common.hlsl"

// Depth stored where there is no scene and no cloud (fits a half float).
#define AGES_SKY_CLOUD_MAX_DEPTH_KM 63000.0

struct AgesSkyCloudLayer
{
    float3 centerCR;     // planet centre, host units
    float planetRadius;  // host units
    float bottomRadius;
    float topRadius;
    float invThickness;
    bool enabled;
};

AgesSkyCloudLayer AgesSkyCloudGetLayer()
{
    float kmToWorld = AgesSkyKmToWorld();
    float4 radii = AgesSky.clouds.layer;

    AgesSkyCloudLayer layer;
    layer.centerCR = AgesSky.clouds.layer_center_km.xyz * kmToWorld;
    layer.planetRadius = radii.x * kmToWorld;
    layer.bottomRadius = radii.y * kmToWorld;
    layer.topRadius = radii.z * kmToWorld; // AGES-AXIS-OK: packed radius
    layer.invThickness = 1.0 / max(layer.topRadius - layer.bottomRadius, 1.0e-6);
    layer.enabled = radii.w > 0.0;
    return layer;
}

// 0 at the bottom of the layer, 1 at the top. altitudeInLayer is in host units
// above the bottom, not clamped.
float AgesSkyCloudHeightFraction(AgesSkyCloudLayer layer, float3 positionCR, out float altitudeInLayer)
{
    altitudeInLayer = length(positionCR - layer.centerCR) - layer.bottomRadius;
    return saturate(altitudeInLayer * layer.invThickness);
}

// Both intersections of a ray (unit direction) with a sphere at the origin.
bool AgesSkyCloudRaySphere(float3 origin, float3 direction, float radius, out float2 t)
{
    float b = dot(origin, direction);
    float closest = length(origin - direction * b);
    float h = (radius - closest) * (radius + closest);
    t = -1.0;
    bool hit = h >= 0.0;
    if (hit)
    {
        float s = sqrt(h);
        t = float2(-b - s, -b + s);
    }
    return hit;
}

// Whole steps from t that can be skipped without passing startDistance, the
// distance from the camera before which empty space skipping found nothing.
uint AgesSkyCloudSkipSteps(float startDistance, float t, float stepT)
{
    uint steps = 0u;
    if (stepT > 0.0 && startDistance > t)
        steps = uint(min((startDistance - t) / stepT, 1.0e6));
    return steps;
}

// The view ray through a viewport UV without the temporal jitter.
void AgesSkyCloudViewRay(float2 viewportUv, out float3 originCR, out float3 direction)
{
    float3 nearPoint = AgesSkyPositionFromDepth(viewportUv, AgesSkyNearRawDepth(), AgesSky.view.clip_to_cr_unjittered);
    if (AgesSkyIsOrthographic())
    {
        originCR = nearPoint;
        direction = AgesSky.view.view_forward.xyz;
    }
    else
    {
        originCR = 0.0;
        direction = normalize(nearPoint);
    }
}

// Distance along a view ray to a raw depth, host units; far depth is no scene.
float AgesSkyCloudSceneDistance(float2 viewportUv, float raw, float3 rayOriginCR)
{
    float maxDistance = AGES_SKY_CLOUD_MAX_DEPTH_KM * AgesSkyKmToWorld();
    float distance = maxDistance;
    if (!AgesSkyIsFarDepth(raw))
    {
        float3 position = AgesSkyPositionFromDepth(viewportUv, raw, AgesSky.view.clip_to_cr_unjittered);
        distance = min(length(position - rayOriginCR), maxDistance);
    }
    return distance;
}

#endif
