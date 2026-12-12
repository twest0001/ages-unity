// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/PostProcessLensFlares.usf (LensFlareBlurVS/PS, LensFlareCompositePS),
//           Engine/Shaders/Private/PostProcessCommon.ush (DiscMask),
//           Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessLensFlares.cpp (quad placement)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: one procedural draw of 6 vertices per flare pixel, a computed round
// aperture instead of a bokeh texture, pixel centres, ghosts in one draw.
#ifndef AGES_POST_LENS_FLARES_INCLUDED
#define AGES_POST_LENS_FLARES_INCLUDED

#include "../../ShaderLibrary/ages_post_bindings.hlsl"

#define AGES_POST_GUARD_BAND_SCALE 2.0f

Texture2D<float4> _AgesPostFlareSource;
SamplerState sampler_LinearClamp;

float AgesPostDiscMask(float2 screenPos)
{
    const float x = saturate(1.0f - dot(screenPos, screenPos));
    return x * x;
}

// Screen position (-1..1, +y toward higher texture rows) to clip space.
float4 AgesPostClip(float2 screenPos)
{
    float4 position = float4(screenPos, 0.0f, 1.0f);
#if UNITY_UV_STARTS_AT_TOP
    position.y = -position.y;
#endif
    return position;
}

float2 AgesPostQuadCorner(uint vertex)
{
    const uint v = vertex % 6u;
    return float2(float(v % 2u), (v > 1u && v < 5u) ? 1.0f : 0.0f);
}

struct AgesPostFlareVaryings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1; // blur: the pixel's colour. composite: xy = screen position, zw = ghost index
};

// One aperture-shaped quad per bright pixel of the downsampled scene.
AgesPostFlareVaryings AgesPostFlareBlurVertex(uint vertex : SV_VertexID)
{
    const uint2 size = (uint2)flares_setup.zw;
    const uint index = vertex / 6u;
    const uint2 tile = uint2(index % size.x, index / size.x);
    const float2 uv = (float2(tile) + 0.5f) / flares_setup.zw;
    const float2 corner = AgesPostQuadCorner(vertex);

    float2 screenPos = (uv * 2.0f - 1.0f) / AGES_POST_GUARD_BAND_SCALE;
    float4 color = _AgesPostFlareSource.SampleLevel(sampler_LinearClamp, uv, 0);
    color.rgb *= AgesPostDiscMask(screenPos);

    const float kernelSize = flares_setup.x;
    const float thresholdScale = dot(color.rgb, 1.0f) < flares_setup.y ? 0.0f : 1.0f;
    color *= 1.0f / max(1.0f, kernelSize * kernelSize);
    screenPos += 2.0f * (corner - 0.5f) / flares_setup.zw * kernelSize * thresholdScale;

    AgesPostFlareVaryings o;
    o.position = AgesPostClip(screenPos);
    o.uv = corner;
    o.color = color;
    return o;
}

float4 AgesPostFlareBlurFragment(AgesPostFlareVaryings i) : SV_Target
{
    const float radius = length(i.uv * 2.0f - 1.0f);
    const float aperture = 1.0f - smoothstep(0.85f, 1.0f, radius);
    return float4(i.color.rgb * aperture, 1.0f);
}

// The blurred image drawn once per ghost, scaled about the screen centre.
AgesPostFlareVaryings AgesPostFlareCompositeVertex(uint vertex : SV_VertexID)
{
    const uint ghost = vertex / 6u;
    const float2 corner = AgesPostQuadCorner(vertex);
    const float2 screenPos = (corner * 2.0f - 1.0f) * flares_ghosts[ghost].w;

    AgesPostFlareVaryings o;
    o.position = AgesPostClip(screenPos);
    o.uv = corner;
    o.color = float4(screenPos, float(ghost), 0.0f);
    return o;
}

float4 AgesPostFlareCompositeFragment(AgesPostFlareVaryings i) : SV_Target
{
    const uint ghost = (uint)(i.color.z + 0.5f);
    const float mask = AgesPostDiscMask(i.color.xy) * AgesPostDiscMask(i.color.xy * 0.8f);
    const float3 blurred = _AgesPostFlareSource.Sample(sampler_LinearClamp, i.uv).rgb;
    return float4(blurred * flares_ghosts[ghost].rgb * mask, 0.0f);
}

#endif
