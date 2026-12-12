// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsRayTracing.usf
// Original: Engine/Shaders/Private/MegaLights/MegaLightsRayTracing.ush
// Original: Engine/Shaders/Private/RayTracing/RayTracingCommon.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Trace list compaction, indirect arguments, and the per-sample ray setup that
// both tracers share. Entry points: AgesMLCompactTraces, AgesMLInitTraceArgs.
//
// The adapter includes this after the sample header (Sampling/
// AgesMLSampleCommon.hlsl) and after defining:
//   float  AgesMLDeviceDepth(uint2 pixel)
//   bool   AgesMLIsSurface(uint2 pixel)
//   float3 AgesMLSurfaceNormal(uint2 pixel)
//   float3 AgesMLRelPositionAt(float2 pixelCentre, float deviceZ)
#ifndef AGES_ML_TRACE_COMMON_HLSL
#define AGES_ML_TRACE_COMMON_HLSL

#include "../Denoise/DenoiseCommon.hlsl"

RWTexture2D<uint> _AgesMLSamples;
RWTexture2D<uint> _AgesMLSampleRays;
RWStructuredBuffer<uint> _AgesMLOutTraceList;
RWByteAddressBuffer _AgesMLOutTraceCounter;    // one word: traces appended
RWByteAddressBuffer _AgesMLOutTraceArgs;       // indirect dispatch groups xyz
StructuredBuffer<uint> _AgesMLTraceList;
ByteAddressBuffer _AgesMLTraceCount;           // the counter buffer

uint2 _AgesMLSampleSize;                       // downsampled size x samples layout
uint2 _AgesMLSampleLayout;                     // samples per downsampled pixel x, y
uint2 _AgesMLViewSize;
float _AgesMLTraceNormalBias;
float _AgesMLMinNormalBias;                    // 0.1 mm in world units

uint AgesMLPackTraceTexel(uint2 coord) { return (coord.y & 0xFFFFu) | (coord.x << 16); }
uint2 AgesMLUnpackTraceTexel(uint p) { return uint2(p >> 16, p & 0xFFFFu); }

#define AGES_ML_TRACE_GROUP (AGES_ML_TILE_SIZE * AGES_ML_TILE_SIZE)
// Groups per row of the indirect dispatch: one dimension holds at most 65535,
// fewer than the samples of a 4K view need.
#define AGES_ML_TRACE_ROW 32768u
groupshared uint gAgesMLTraceCount;
groupshared uint gAgesMLTraceOffset;
groupshared uint gAgesMLTraces[AGES_ML_TRACE_GROUP];

// The counter is zero before this runs.
[numthreads(AGES_ML_TILE_SIZE, AGES_ML_TILE_SIZE, 1)]
void AgesMLCompactTraces(uint3 dispatchId : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    if (groupIndex == 0u)
        gAgesMLTraceCount = 0u;
    GroupMemoryBarrierWithGroupSync();

    uint2 coord = dispatchId.xy;
    if (all(coord < _AgesMLSampleSize) && !AgesMLUnpackSampleRay(_AgesMLSampleRays[coord]).completed)
    {
        uint slot;
        InterlockedAdd(gAgesMLTraceCount, 1u, slot);
        gAgesMLTraces[slot] = AgesMLPackTraceTexel(coord);
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex == 0u)
    {
        uint offset;
        _AgesMLOutTraceCounter.InterlockedAdd(0, gAgesMLTraceCount, offset);
        gAgesMLTraceOffset = offset;
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex < gAgesMLTraceCount)
        _AgesMLOutTraceList[gAgesMLTraceOffset + groupIndex] = gAgesMLTraces[groupIndex];
}

[numthreads(1, 1, 1)]
void AgesMLInitTraceArgs()
{
    uint count = _AgesMLOutTraceCounter.Load(0);
    uint groups = (count + AGES_ML_TRACE_GROUP - 1u) / AGES_ML_TRACE_GROUP;
    uint rows = (groups + AGES_ML_TRACE_ROW - 1u) / AGES_ML_TRACE_ROW;
    _AgesMLOutTraceArgs.Store3(0, uint3(min(groups, AGES_ML_TRACE_ROW), rows, 1u));
}

struct AgesMLTraceSetup
{
    float3 origin;      // camera-relative, biased off the surface
    float3 direction;
    float distance_;
};

// Pushes a ray origin off the surface, further at grazing angles.
float3 AgesMLApplyPositionBias(float3 origin, float3 direction, float3 normal, float maxNormalBias)
{
    float minBias = _AgesMLMinNormalBias;
    float maxBias = max(minBias, maxNormalBias);
    return origin + normal * lerp(maxBias, minBias, saturate(dot(normal, direction)));
}

// False when the sample's pixel has no surface. setup.origin is the surface
// itself: each tracer applies its own bias.
bool AgesMLSetupTrace(uint2 coord, AgesMLSampleRay ray, out AgesMLTraceSetup setup, out float3 normal, out uint2 pixel)
{
    setup = (AgesMLTraceSetup)0;
    normal = 0.0;
    uint2 downsampled = coord / _AgesMLSampleLayout;
    pixel = min(AgesMLDownsampledToPixel(downsampled), _AgesMLViewSize - 1u);
    bool hasSurface = AgesMLIsSurface(pixel);
    if (hasSurface)
    {
        float3 position = AgesMLRelPositionAt(float2(pixel) + 0.5, AgesMLDeviceDepth(pixel));
        uint lightIndex = AgesMLUnpackSample(_AgesMLSamples[coord]).lightIndex;
        float3 direction;
        float rayLength;
        AgesMLGetLightSampleRay(position, lightIndex, ray.uv, direction, rayLength);
        normal = AgesMLSurfaceNormal(pixel);

        setup.origin = position;
        setup.direction = direction;
        setup.distance_ = rayLength;
    }
    return hasSurface;
}

void AgesMLStoreOccluded(uint2 coord, AgesMLSampleRay ray)
{
    ray.completed = true;
    _AgesMLSampleRays[coord] = AgesMLPackSampleRay(ray);
    _AgesMLSamples[coord] = AgesMLSetSampleVisible(_AgesMLSamples[coord], false);
}

#endif // AGES_ML_TRACE_COMMON_HLSL
