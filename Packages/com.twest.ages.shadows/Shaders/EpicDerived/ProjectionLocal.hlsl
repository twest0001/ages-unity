// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionSpot.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjection.usf
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapSMRTCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shadow factors of up to four spot or point lights for every pixel, one per
// channel (1 = lit). Entry point: AgesVsmProjectLocal. Changes from the
// original: the lights are the ones the host lists (no light grid) and are
// described by their projection records alone, so spot cone attenuation is left
// to shading. With receiver masks the mip sampled is no finer than the one the
// receiver marked.
#ifndef AGES_VSM_PROJECTION_LOCAL_HLSL
#define AGES_VSM_PROJECTION_LOCAL_HLSL

#include "ProjectionDirectional.hlsl"
#include "Common/AgesVsmFootprint.hlsl"

#define AGES_VSM_MAX_LOCAL_PROJECTIONS 4

RWTexture2D<float4> _AgesVsmLocalShadow;
uint4 _AgesVsmLocalVsmIds;          // the first map of each light
uint _AgesVsmLocalCount;

// Casters are only in the mips the receivers marked, so a light with receiver
// masks must not look at a finer one.
uint AgesVsmGetMipLevelLocalFromReceiver(AgesVsmProjection projection, float3 shadowTranslatedWorld, float sceneDepth)
{
    if (!projection.useReceiverMask)
        return 0u;
    return AgesVsmGetMipLevelLocal(AgesVsmCalcPixelFootprintLocal(projection, shadowTranslatedWorld, sceneDepth),
                                   AgesVsmMipModeLocal(), projection.resolutionLodBias,
                                   AgesVsmGlobalResolutionLodBias(), 0.0f);
}

// The depth of the best mapped mip not finer than minMipLevel.
bool AgesVsmSampleLocal(AgesVsmHandle handle, float2 uv, uint minMipLevel, out float depth)
{
    // A texel at 1 belongs to no page.
    const AgesVsmPageTranslation page =
        AgesVsmShadowVirtualToPhysicalUV(handle, min(uv, 0.99999994f), minMipLevel);
    depth = 0.0f;
    if (!page.isValid)
        return false;
    depth = asfloat(_AgesVsmPhysicalPool.Load(uint4(page.physicalTexelAddress, 0u, 0u)));
    return true;
}

// ---- SMRT over one map or two cube faces -------------------------------------
struct AgesVsmSmrtSingleRayState
{
    AgesVsmHandle handle;
    float3 rayStartUvz;
    float3 rayStepUvz;
    float  extrapolateSlope;
    uint   minMipLevel;
};

AgesVsmSmrtSingleRayState AgesVsmSmrtSingleRayInitialize(
    AgesVsmHandle handle, float3 rayStartShadowTranslatedWorld, float3 rayEndShadowTranslatedWorld,
    float extrapolateSlope, float depthBias, uint mipLevel, bool clampUvs)
{
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);
    const float4 startH = mul(float4(rayStartShadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);
    const float4 endH = mul(float4(rayEndShadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);
    float3 start = startH.xyz / startH.w;
    const float3 step = endH.xyz / endH.w - start;
    // Offsets can move the start slightly off a spot light's map. Not for rays
    // that cross cube faces.
    if (clampUvs)
        start.xy = saturate(start.xy);
    start.z += depthBias;

    AgesVsmSmrtSingleRayState result;
    result.handle = handle;
    result.rayStartUvz = start;
    result.rayStepUvz = step;
    result.extrapolateSlope = extrapolateSlope * step.z;
    result.minMipLevel = max(mipLevel, projection.minMipLevel);
    return result;
}

AgesVsmSmrtSample AgesVsmSmrtFindSample(inout AgesVsmSmrtSingleRayState rayState, float sampleTime)
{
    const float3 uvz = rayState.rayStartUvz + rayState.rayStepUvz * sampleTime;
    AgesVsmSmrtSample result;
    result.valid = false;
    result.sampleDepth = 0.0f;
    result.referenceDepth = uvz.z;
    result.extrapolateSlope = rayState.extrapolateSlope;
    result.resetExtrapolation = false;
    if (all(uvz.xy == saturate(uvz.xy)))
        result.valid = AgesVsmSampleLocal(rayState.handle, uvz.xy, rayState.minMipLevel, result.sampleDepth);
    return result;
}

#define AGES_VSM_SMRT_RAY_STATE AgesVsmSmrtSingleRayState
#include "SmrtRayCast.hlsl"
#undef AGES_VSM_SMRT_RAY_STATE

struct AgesVsmSmrtTwoFaceRayState
{
    AgesVsmSmrtSingleRayState face0;    // of the ray start
    AgesVsmSmrtSingleRayState face1;    // of the ray end
    bool sampleInFace1;
};

AgesVsmSmrtSample AgesVsmSmrtFindSample(inout AgesVsmSmrtTwoFaceRayState rayState, float sampleTime)
{
    // Samples go from the end of the ray to its start, so they begin in face1.
    AgesVsmSmrtSample result;
    if (rayState.sampleInFace1)
    {
        result = AgesVsmSmrtFindSample(rayState.face1, sampleTime);
        if (!result.valid)
        {
            result = AgesVsmSmrtFindSample(rayState.face0, sampleTime);
            result.resetExtrapolation = true;
            rayState.sampleInFace1 = false;
        }
    }
    else
    {
        result = AgesVsmSmrtFindSample(rayState.face0, sampleTime);
    }
    return result;
}

#define AGES_VSM_SMRT_RAY_STATE AgesVsmSmrtTwoFaceRayState
#include "SmrtRayCast.hlsl"
#undef AGES_VSM_SMRT_RAY_STATE

// Whether a ray from a point of the light's shadow translated world reaches the
// light unoccluded, for either light type. lightHandle is the light's first map.
bool AgesVsmShadowRayHitsLocal(AgesVsmHandle lightHandle, bool isPoint, float3 rayStart, float3 rayEnd,
                               float depthBias, uint mipLevel, int numSteps, float stepOffset,
                               float extrapolateSlope)
{
    AgesVsmHandle startFace = lightHandle;
    AgesVsmHandle endFace = lightHandle;
    if (isPoint)
    {
        // All faces share the light's translation, so one position serves them all.
        startFace = lightHandle.MakeOffset(int(AgesVsmCubeFace(rayStart)));
        endFace = lightHandle.MakeOffset(int(AgesVsmCubeFace(rayEnd)));
    }
    if (startFace.id != endFace.id)
    {
        AgesVsmSmrtTwoFaceRayState rayState;
        rayState.face0 = AgesVsmSmrtSingleRayInitialize(startFace, rayStart, rayEnd, extrapolateSlope,
                                                        depthBias, mipLevel, false);
        rayState.face1 = AgesVsmSmrtSingleRayInitialize(endFace, rayStart, rayEnd, extrapolateSlope,
                                                        depthBias, mipLevel, false);
        rayState.sampleInFace1 = true;
        return AgesVsmSmrtRayCast(rayState, numSteps, stepOffset).validHit;
    }
    AgesVsmSmrtSingleRayState rayState = AgesVsmSmrtSingleRayInitialize(
        endFace, rayStart, rayEnd, extrapolateSlope, depthBias, mipLevel, !isPoint);
    return AgesVsmSmrtRayCast(rayState, numSteps, stepOffset).validHit;
}

// ---- trace ------------------------------------------------------------------
float AgesVsmOptimalSlopeBiasLocal(AgesVsmHandle handle, float3 shadowTranslatedWorld, float2 depthSlopeUv)
{
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);
    float4 uvz = mul(float4(shadowTranslatedWorld, 1.0f), projection.translatedWorldToShadowUv);
    uvz.xyz /= uvz.w;
    const AgesVsmPageTranslation page =
        AgesVsmShadowVirtualToPhysicalUV(handle, saturate(uvz.xy) * 0.99999994f, projection.minMipLevel);
    const float mipLevelDim = float(AgesVsmCalcLevelDimsTexels(page.lodOffset));
    const float2 texelCenterOffsetUv =
        (float2(page.virtualTexelAddress) + 0.5f - page.virtualTexelAddressFloat) / mipLevelDim;
    return 2.0f * max(0.0f, dot(depthSlopeUv, texelCenterOffsetUv));
}

float3x3 AgesVsmGetTangentBasis(float3 tangentZ)
{
    const float basisSign = tangentZ.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -rcp(basisSign + tangentZ.z);
    const float b = tangentZ.x * tangentZ.y * a;
    const float3 tangentX = float3(1.0f + basisSign * a * tangentZ.x * tangentZ.x, basisSign * b, -basisSign * tangentZ.x);
    const float3 tangentY = float3(b, basisSign + a * tangentZ.y * tangentZ.y, -tangentZ.y);
    return float3x3(tangentX, tangentY, tangentZ);
}

// Rays stop short of the light, where the projection becomes extreme.
float AgesVsmClampedRayDistanceScaleLocal(float cosTheta)
{
    const float sinTheta = sqrt(1.0f - cosTheta * cosTheta);
    return 0.75f * saturate(1.5f / (cosTheta + AgesVsmSmrtCotMaxRayAngleFromLight() * sinTheta));
}

// Fraction of rays that reach the light. Positions are in the light's shadow
// translated world, where the light is the origin.
float AgesVsmTraceLocal(AgesVsmHandle lightHandle, AgesVsmProjection projection, bool isPoint, uint2 pixelPos,
                        float sceneDepth, float3 shadowTranslatedWorld, float rayStartOffset, float noise,
                        float3 worldNormal)
{
    const AgesVsmSmrtTraceSettings settings = AgesVsmGetSmrtTraceSettingsLocal();
    const float3 toLight = -shadowTranslatedWorld;
    const float distanceToLight = length(toLight);
    const float3 coneAxis = toLight / distanceToLight;
    const float coneSin = min(projection.lightSourceRadius / distanceToLight, 0.999f);

    const float2 depthSlopeUv = AgesVsmComputeDepthSlopeDirectionalUv(projection, worldNormal);

    // Roughly the footprint marking used, so that the bias and dither follow the texels.
    const float resolutionScale = max(0.001f,
        AgesVsmViewPixelRadiusWorld(sceneDepth) * exp2(projection.resolutionLodBias));
    // World units to depth, radially symmetric so it agrees across cube faces.
    const float depthFunctionScale = abs(projection.shadowViewToClip[3][2] / dot(toLight, toLight));
    const float ditherScale = settings.texelDitherScale * projection.texelDitherScale * resolutionScale;
    const float maxDitherSlope = AgesVsmSmrtMaxSlopeBiasLocal() * ditherScale;
    const float maxDepthBias = AgesVsmSmrtMaxSlopeBiasLocal() * resolutionScale * depthFunctionScale;

    // The receiver's plane in the frame of the cone, to offset ray origins along it.
    const float3x3 coneToWorld = AgesVsmGetTangentBasis(coneAxis);
    const float3 normalTangent = mul(coneToWorld, worldNormal);
    const float2 depthSlopeTangent = -normalTangent.xy / normalTangent.z;

    const uint mipLevel = AgesVsmGetMipLevelLocalFromReceiver(projection, shadowTranslatedWorld, sceneDepth);

    // A point source needs no steps along the ray.
    const int samplesPerRay = coneSin == 0.0f ? 0 : settings.samplesPerRay;
    const uint maxRayCount = uint(max(settings.rayCount, 1));

    uint rayMissCount = 0u;
    uint i = 0u;
    float stepOffset = noise;
    for (; i < maxRayCount; i++)
    {
        const float4 randomSample = AgesVsmGetRandomSample(pixelPos, _AgesVsmViewLightCounts.w, i, maxRayCount);
        const float2 lightUv = AgesVsmUniformSampleDiskConcentric(randomSample.xy) * coneSin;
        const float cosTheta = sqrt(1.0f - dot(lightUv, lightUv));
        const float3 direction = mul(float3(lightUv, cosTheta), coneToWorld);

        float3 origin = shadowTranslatedWorld;
        if (ditherScale > 0.0f)
        {
            const float2 randomOffset = (randomSample.zw - 0.5f) * ditherScale;
            const float offsetZ = min(maxDitherSlope, 2.0f * max(0.0f, dot(depthSlopeTangent, randomOffset)));
            origin += mul(float3(randomOffset, offsetZ), coneToWorld);
        }

        const float clampedEnd = distanceToLight * AgesVsmClampedRayDistanceScaleLocal(cosTheta);
        const float start = min(rayStartOffset, clampedEnd - 1e-6f);
        const float3 rayStart = origin + direction * start;
        const float3 rayEnd = origin + direction * clampedEnd;

        float depthBias = 0.0f;
        if (maxDepthBias > 0.0f)
        {
            // Clamped, or degenerate slopes flicker lit pixels.
            AgesVsmHandle startFace = lightHandle;
            float2 slope = depthSlopeUv;
            if (isPoint)
            {
                startFace = lightHandle.MakeOffset(int(AgesVsmCubeFace(rayStart)));
                slope = AgesVsmComputeDepthSlopeDirectionalUv(AgesVsmGetProjection(startFace), worldNormal);
            }
            depthBias = min(maxDepthBias, AgesVsmOptimalSlopeBiasLocal(startFace, rayStart, slope));
        }

        const bool hit = AgesVsmShadowRayHitsLocal(lightHandle, isPoint, rayStart, rayEnd, depthBias, mipLevel,
                                                   samplesPerRay, stepOffset, settings.extrapolateMaxSlope);
        if (!hit)
            ++rayMissCount;

#if AGES_VSM_WAVE_OPS
        if (maxRayCount > 1u && settings.adaptiveRayCount > 0)
        {
            if (i == 0u)
            {
                if (WaveActiveAllTrue(!hit))
                    break;
            }
            else if (i >= uint(settings.adaptiveRayCount))
            {
                if (WaveActiveAllTrue(rayMissCount == 0u))
                    break;
            }
        }
#endif
        // A new step phase for each ray.
        stepOffset = frac(stepOffset + 0.61803398875f);
    }
    return float(rayMissCount) / float(min(i + 1u, maxRayCount));
}

// The shadow factor of one light at one receiver.
float AgesVsmLocalShadow(uint vsmId, uint2 pixelPos, float3 translatedWorld, float3 worldNormal,
                         bool hasShadingNormal, float noise)
{
    const AgesVsmHandle lightHandle = AgesVsmMakeHandle(vsmId);
    const AgesVsmProjection light = AgesVsmGetProjection(lightHandle);
    const bool isPoint = light.lightType == AGES_VSM_LIGHT_TYPE_POINT;
    const float3 receiver = AgesVsmRebaseTranslatedWorld(light, translatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);

    const float distanceSq = dot(receiver, receiver);
    if (distanceSq >= light.lightRadius * light.lightRadius || !(distanceSq > 0.0f))
        return 1.0f;                        // out of range: the light does not reach it
    if (hasShadingNormal && _AgesVsmViewMarking.z > 0.0f)
    {
        // Surfaces facing away are dark from their shading already.
        const float sinAlpha = sqrt(saturate(light.lightSourceRadius * light.lightSourceRadius / (distanceSq + 1.0f)));
        if (dot(worldNormal, -receiver * rsqrt(distanceSq)) < -sinAlpha)
            return 1.0f;
    }

    const float sceneDepth = AgesVsmViewDepth(translatedWorld);
    const float3 biasedTranslatedWorld = translatedWorld + worldNormal * AgesVsmGetNormalBiasLength(translatedWorld);
    float3 biased = AgesVsmRebaseTranslatedWorld(light, biasedTranslatedWorld,
        _AgesVsmViewPreViewHigh.xyz, _AgesVsmViewPreViewLow.xyz);

    const float depthScale = _AgesVsmViewBias.y > 0.0f ? sceneDepth : 1.0f;
    const float screenRayLength = AgesVsmScreenRayLength() * depthScale * _AgesVsmViewBias.w;
    float rayStartOffset = screenRayLength;
    if (screenRayLength > 0.0f)
        rayStartOffset = AgesVsmScreenRayCast(biasedTranslatedWorld, normalize(-biased), screenRayLength, noise);

    AgesVsmHandle handle = lightHandle;
    if (isPoint)
        handle = lightHandle.MakeOffset(int(AgesVsmCubeFace(biased)));
    const AgesVsmProjection projection = AgesVsmGetProjection(handle);

    if (AgesVsmSmrtRayCountLocal() > 0)
        return AgesVsmTraceLocal(lightHandle, projection, isPoint, pixelPos, sceneDepth, biased, rayStartOffset,
                                 noise, worldNormal);

    // One biased sample.
    const float4 uvzH = mul(float4(biased, 1.0f), projection.translatedWorldToShadowUv);
    const float3 uvz = uvzH.xyz / uvzH.w;
    float depth;
    const uint mipLevel = max(AgesVsmGetMipLevelLocalFromReceiver(projection, biased, sceneDepth), projection.minMipLevel);
    if (!AgesVsmSampleLocal(handle, saturate(uvz.xy), mipLevel, depth))
        return 1.0f;
    const float2 depthSlopeUv = AgesVsmComputeDepthSlopeDirectionalUv(projection, worldNormal);
    const float slopeBias = min(AgesVsmOptimalSlopeBiasLocal(handle, biased, depthSlopeUv),
                                abs(100.0f * projection.shadowViewToClip[3][2] / distanceSq));
    return depth - slopeBias > uvz.z ? 0.0f : 1.0f;
}

[numthreads(8, 8, 1)]
void AgesVsmProjectLocal(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixelPos = _AgesVsmViewRect.xy + dispatchThreadId.xy;
    if (any(pixelPos >= _AgesVsmViewRect.xy + uint2(_AgesVsmViewSize.xy)))
        return;

    float4 factors = float4(1.0f, 1.0f, 1.0f, 1.0f);
    const float deviceZ = _AgesVsmSceneDepth[pixelPos];
    if (deviceZ > 0.0f)
    {
        const float3 translatedWorld = AgesVsmSvPositionToTranslatedWorld(float2(pixelPos) + 0.5f, deviceZ);
        float3 worldNormal = float3(0.0f, 0.0f, 0.0f);
        bool hasShadingNormal = false;
#if AGES_VSM_HAS_NORMALS
        worldNormal = AGES_VSM_LOAD_WORLD_NORMAL(pixelPos);
        const float normalLengthSq = dot(worldNormal, worldNormal);
        hasShadingNormal = normalLengthSq > 0.01f;
        if (hasShadingNormal)
            worldNormal *= rsqrt(normalLengthSq);
#endif
        if (!hasShadingNormal)
            worldNormal = AgesVsmNormalFromDepth(int2(pixelPos), translatedWorld);

        const float noise = AgesVsmInterleavedGradientNoise(float2(pixelPos), float(_AgesVsmViewLightCounts.w % 8u));
        for (uint i = 0u; i < min(_AgesVsmLocalCount, uint(AGES_VSM_MAX_LOCAL_PROJECTIONS)); i++)
        {
            float factor = AgesVsmLocalShadow(_AgesVsmLocalVsmIds[i], pixelPos, translatedWorld, worldNormal,
                                              hasShadingNormal, noise);
            // A little dither against banding in the penumbra.
            const float noiseScale = 1.0f / 15.0f;
            if (factor > noiseScale / 4.0f && factor < 1.0f)
                factor = saturate(factor + (noise - 0.5f) * noiseScale);
            factors[i] = factor;
        }
    }
    _AgesVsmLocalShadow[pixelPos] = factors;
}

#endif // AGES_VSM_PROJECTION_LOCAL_HLSL
