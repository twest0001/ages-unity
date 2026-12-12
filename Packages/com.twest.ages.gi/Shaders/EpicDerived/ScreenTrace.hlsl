// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/HZBTracing.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Stackless traversal of the closest-depth pyramid, with full resolution depth as
// the finest level. Not ported: wave-occupancy early out, bilinear depth.
// Include after AgesGiGpu.hlsl. Reversed Z only.
#ifndef AGES_GI_SCREEN_TRACE_HLSL
#define AGES_GI_SCREEN_TRACE_HLSL

Texture2D<float> _AgesGiSceneDepth;
Texture2D<float> _AgesGiClosestHzb;

// Where the segment from a (inside the box) towards b leaves the box, 0..1.
float AgesGiClipSegment(float3 a, float3 b, float3 boxMin, float3 boxMax)
{
    float3 inv = rcp(b - a);
    float3 t0 = (boxMin - a) * inv;
    float3 t1 = (boxMax - a) * inv;
    float3 exits = max(t0, t1);
    return saturate(min(exits.x, min(exits.y, exits.z)));
}

// Origin must be on screen, direction unit length. hitUv is the hit, or the last
// point known to be in front of everything.
bool AgesGiTraceScreen(float3 origin, float3 direction, float maxDistance, uint maxIterations, float relativeThickness, out float2 hitUv)
{
    float4 start = AgesGiProject(_AgesGiViewProj, origin);
    float3 startUv = float3(start.xy * _AgesGiHzbInfo.xy, start.z);

    // End the ray before it crosses the camera plane so that its projection stays valid.
    float depthStep = dot(float4(direction, 0), _AgesGiViewProj[3]);
    float rayLength = depthStep < 0 ? min(-0.99 * start.w / depthStep, maxDistance) : maxDistance;
    float4 end = AgesGiProject(_AgesGiViewProj, origin + direction * rayLength);
    float3 endUv = float3(end.xy * _AgesGiHzbInfo.xy, end.z);
    endUv = startUv + (endUv - startUv) * AgesGiClipSegment(startUv, endUv, float3(0, 0, 0), float3(_AgesGiHzbInfo.xy, 1));

    const int baseMip = -1;
    int mip = baseMip;
    float3 dir = endUv - startUv;
    dir.x = abs(dir.x) < 1e-7 ? 1e-7 : dir.x;
    dir.y = abs(dir.y) < 1e-7 ? 1e-7 : dir.y;
    float3 invDir = rcp(dir);
    float time = 0;
    float lastAboveTime = 0;
    float2 floorOffset = float2(dir.x < 0 ? -0.005 : 1.005, dir.y < 0 ? -0.005 : 1.005);

    // Step out of the starting texel without testing it, to avoid self-intersection.
    {
        float2 texel = _AgesGiHzbInfo.zw * 0.5;
        float2 plane = (floor(startUv.xy / texel) + floorOffset) * texel;
        float2 t = (plane - startUv.xy) * invDir.xy;
        time = min(t.x, t.y);
    }
    float3 ray = startUv + time * dir;

    uint iterations = 0;
    while (mip >= baseMip && iterations < maxIterations && time < 1.0)
    {
        float2 texel = exp2((float)mip) * _AgesGiHzbInfo.zw;
        float2 plane = (floor(ray.xy / texel) + floorOffset) * texel;
        float tileZ = mip < 0
            ? _AgesGiSceneDepth.SampleLevel(AgesGi_point_clamp_sampler, ray.xy / _AgesGiHzbInfo.xy, 0)
            : _AgesGiClosestHzb.SampleLevel(AgesGi_point_clamp_sampler, ray.xy, mip);

        float3 t = (float3(plane, tileZ) - startUv) * invDir;
        t.z = dir.z < 0 ? t.z : 1.0;
        float intersection = min(t.x, t.y);

        bool above = ray.z > tileZ;
        bool skipped = above;
        intersection = min(intersection, t.z);
        skipped = skipped && (intersection != t.z);

        if (skipped) lastAboveTime = intersection;
        time = above ? intersection : time;
        ray = startUv + time * dir;
        mip += skipped ? 1 : -1;
        iterations++;
    }

    ray = startUv + (iterations > 0 ? min(time, 1.0) : 0.0) * dir;

    bool hit = false;
    if (mip < baseMip && time < 1.0)
    {
        float tileZ = _AgesGiSceneDepth.SampleLevel(AgesGi_point_clamp_sampler, ray.xy / _AgesGiHzbInfo.xy, 0);
        float surface = AgesGiLinearDepth(tileZ);
        hit = !AgesGiIsSky(tileZ) && (AgesGiLinearDepth(ray.z) - surface) < relativeThickness * max(surface, 0.00001);
        if (!hit) ray = startUv + lastAboveTime * dir;
    }

    hitUv = ray.xy / _AgesGiHzbInfo.xy;
    return hit;
}

#endif // AGES_GI_SCREEN_TRACE_HLSL
