// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/ScreenSpaceShadowRayCast.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Modified by AGES: view space in, depth as k (larger is nearer), engine-neutral
// bindings; hair and Substrate removed.
#ifndef AGES_SSLIGHT_TRACE_HLSL
#define AGES_SSLIGHT_TRACE_HLSL

#include "../../ShaderLibrary/ages_sslight_common.hlsl"

float AgesSSDepthKAt(float2 uv)
{
    int2 p = clamp(int2(uv * AgesSS_Viewport.xy), 0, int2(AgesSS_Viewport.xy) - 1);
    return AgesSSDepthK(AGES_SSLIGHT_LOAD_DEPTH(p));
}

// Distance along the ray to the first hit, or negative on a miss.
float AgesSSCastShadowRay(float3 origin, float3 direction, float ray_length, uint steps, float dither,
                          float tolerance_scale)
{
    float4 start_clip = mul(AgesSS_ViewToClip, float4(origin, 1.0));
    float3 start = AgesSSNdcK(start_clip);
    float3 end = AgesSSNdcK(start_clip + mul(AgesSS_ViewToClip, float4(direction * ray_length, 0.0)));
    float3 along = end - start;
    // The same ray length straight away from the camera sets the thickness.
    float3 depth_probe = AgesSSNdcK(start_clip + mul(AgesSS_ViewToClip, float4(0.0, 0.0, ray_length, 0.0)));

    float step_size = 1.0 / float(steps);
    float tolerance = abs(depth_probe.z - start.z) * step_size * tolerance_scale;
    float start_k = AgesSSDepthKAt(AgesSSNdcToUv(start.xy));
    float time = (dither - 0.5) * step_size + step_size;

    [loop] for (uint i = 0; i < steps; i++)
    {
        float3 sample_pos = start + along * time;
        float scene_k = AgesSSDepthKAt(AgesSSNdcToUv(sample_pos.xy));
        // The start pixel never hits itself.
        if (scene_k != start_k)
        {
            float difference = sample_pos.z - scene_k;
            if (abs(difference + tolerance) < tolerance)
                return all(abs(sample_pos.xy) < 1.0) ? ray_length * time : -1.0;
        }
        time += step_size;
    }
    return -1.0;
}

#endif
