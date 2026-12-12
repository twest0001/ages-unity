// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsRayTracing.usf
// Original: Engine/Shaders/Private/Lumen/LumenScreenTracing.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Screen-space shadow ray per light sample. Entry point: AgesMLTraceScreen,
// dispatched indirectly over the compacted list. A hit ends the sample
// occluded; otherwise the distance walked is stored so a ray-query pass can
// resume from there.
// Changed: the source walks a hierarchical depth buffer; this marches the full
// depth buffer in screen space with a fixed step count (written for AGES).
// Not ported: hair, first person, lighting channels.
//
// The adapter includes this after TraceCommon's requirements and defining:
//   float4 AgesMLRelToClip(float3 relPosition)   GPU clip
//   float2 AgesMLClipToPixel(float4 clip)
//   float  AgesMLLinearDepth(float deviceZ)
//   float  AgesMLNoise(uint2 pixel, uint frame)
#ifndef AGES_ML_SCREEN_TRACE_HLSL
#define AGES_ML_SCREEN_TRACE_HLSL

#include "TraceCommon.hlsl"

uint _AgesMLTraceIterations;
float _AgesMLTraceMaxDistance;
float _AgesMLTraceThickness;      // relative to scene depth

// Returns true on a hit; walked is the length known to be unoccluded.
bool AgesMLMarchScreen(AgesMLTraceSetup s, float noise, out float walked)
{
    walked = 0.0;
    bool hit = false;
    float length_ = min(s.distance_, _AgesMLTraceMaxDistance);
    float4 c0 = AgesMLRelToClip(s.origin);
    if (c0.w > 0.0)
    {
        float4 c1 = AgesMLRelToClip(s.origin + s.direction * length_);
        // Keep the end point in front of the camera.
        if (c1.w < c0.w * 0.05)
        {
            float t = (c0.w * 0.95) / (c0.w - c1.w);
            c1 = lerp(c0, c1, t);
            length_ *= t;
        }

        float2 p0 = AgesMLClipToPixel(c0);
        float2 p1 = AgesMLClipToPixel(c1);
        float invW0 = 1.0 / c0.w;
        float invW1 = 1.0 / c1.w;
        uint steps = max(_AgesMLTraceIterations, 1u);
        float previous = 0.0;
        bool finished = false;
        for (uint i = 0u; i < steps && !finished; ++i)
        {
            float t = ((float)i + noise) / (float)steps;
            float2 p = lerp(p0, p1, t);
            if (any(p < 0.0) || any(p >= float2(_AgesMLViewSize)))
            {
                finished = true;
            }
            else
            {
                // 1/w is linear on screen; w is the view depth.
                float invW = lerp(invW0, invW1, t);
                float rayDepth = 1.0 / invW;
                // Distance along the ray in world units (perspective correct).
                float s3d = t * invW1 / invW;
                uint2 pixel = (uint2)p;
                bool behindSurface = false;
                if (AgesMLIsSurface(pixel))
                {
                    float sceneDepth = AgesMLLinearDepth(AgesMLDeviceDepth(pixel));
                    float behind = rayDepth - sceneDepth;
                    if (behind > 0.0)
                    {
                        // Behind something thin enough: a hit. Behind something of unknown thickness: stop, undecided.
                        hit = behind < _AgesMLTraceThickness * max(sceneDepth, 1e-4);
                        walked = previous;
                        behindSurface = true;
                        finished = true;
                    }
                }
                if (!behindSurface)
                {
                    previous = s3d * length_;
                    walked = previous;
                }
            }
        }
        if (!finished)
            walked = length_;
    }
    return hit;
}

// Lifts the origin by the depth change across half a pixel, since the march
// reads depth at nearest texels.
float3 AgesMLScreenSpaceRayBias(float3 position, float3 normal, uint2 pixel, float deviceZ)
{
    float3 corner = AgesMLRelPositionAt(float2(pixel) + 1.0, deviceZ);
    return position + normal * (abs(dot(corner - position, normal)) * 2.0);
}

[numthreads(AGES_ML_TILE_SIZE * AGES_ML_TILE_SIZE, 1, 1)]
void AgesMLTraceScreen(uint3 dispatchId : SV_DispatchThreadID)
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
    setup.origin = AgesMLScreenSpaceRayBias(setup.origin, normal, pixel, AgesMLDeviceDepth(pixel));
    setup.origin = AgesMLApplyPositionBias(setup.origin, setup.direction, normal, _AgesMLTraceNormalBias);

    float walked;
    bool hit = AgesMLMarchScreen(setup, AgesMLNoise(coord, _AgesMLStateFrameIndex), walked);
    if (hit)
    {
        AgesMLStoreOccluded(coord, ray);
        return;
    }
    if (walked >= setup.distance_ * 0.999)
        ray.completed = true;
    else
        ray.distance_ = walked;
    _AgesMLSampleRays[coord] = AgesMLPackSampleRay(ray);
}

#endif // AGES_ML_SCREEN_TRACE_HLSL
