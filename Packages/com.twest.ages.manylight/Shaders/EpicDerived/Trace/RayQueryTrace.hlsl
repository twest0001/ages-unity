// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsHardwareRayTracing.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Inline ray-query visibility for the samples the screen trace left
// undecided. Entry point: AgesMLTraceRayQuery (needs DXC and inline ray
// tracing). Opaque occluders only. Not ported: ray-generation shaders,
// material re-traces, far field, surface cache hits.
#ifndef AGES_ML_RAY_QUERY_TRACE_HLSL
#define AGES_ML_RAY_QUERY_TRACE_HLSL

#include "TraceCommon.hlsl"

RaytracingAccelerationStructure _AgesMLAccelStruct;
float3 _AgesMLCameraPosition;     // world, to leave camera-relative space
float _AgesMLRayBias;             // constant start distance
float _AgesMLRayNormalBias;
float _AgesMLRayPullbackBias;     // overlap with the screen trace when resuming

[numthreads(AGES_ML_TILE_SIZE * AGES_ML_TILE_SIZE, 1, 1)]
void AgesMLTraceRayQuery(uint3 dispatchId : SV_DispatchThreadID)
{
    uint index = dispatchId.x + dispatchId.y * (AGES_ML_TRACE_ROW * AGES_ML_TRACE_GROUP);
    if (index >= _AgesMLTraceCount.Load(0))
        return;
    uint2 coord = AgesMLUnpackTraceTexel(_AgesMLTraceList[index]);
    AgesMLSampleRay ray = AgesMLUnpackSampleRay(_AgesMLSampleRays[coord]);
    AgesMLTraceSetup setup;
    float3 normal;
    uint2 pixel;
    if (!AgesMLSetupTrace(coord, ray, setup, normal, pixel))
        return;
    setup.origin = AgesMLApplyPositionBias(setup.origin, setup.direction, normal, _AgesMLRayNormalBias);

    RayDesc desc;
    desc.Origin = setup.origin + _AgesMLCameraPosition;
    desc.Direction = setup.direction;
    // Resume where the screen trace stopped.
    desc.TMin = max(ray.distance_ - _AgesMLRayPullbackBias, _AgesMLRayBias);
    desc.TMax = max(desc.TMin, setup.distance_);
    bool hit = false;
    if (desc.TMax > desc.TMin)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
        query.TraceRayInline(_AgesMLAccelStruct, RAY_FLAG_NONE, 0xFF, desc);
        query.Proceed();
        hit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    }
    if (hit)
    {
        AgesMLStoreOccluded(coord, ray);
        return;
    }
    ray.completed = true;
    _AgesMLSampleRays[coord] = AgesMLPackSampleRay(ray);
}

#endif // AGES_ML_RAY_QUERY_TRACE_HLSL
