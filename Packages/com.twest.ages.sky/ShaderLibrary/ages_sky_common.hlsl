// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Shared conventions of the sky shaders: units, the up axis, texture
// coordinates and depth.
//
// "CR" (camera-relative) = world position minus this frame's camera position,
// in host units. UVs follow the render target: viewport UV is 0..1 over the
// view rect, buffer UV is 0..1 over the whole texture (the view rect starts at
// texel 0,0). The y direction relative to clip space comes from the constants.
#ifndef AGES_SKY_COMMON_HLSL
#define AGES_SKY_COMMON_HLSL

#include "ages_sky_bindings.hlsl"

#define AGES_SKY_PI 3.14159265358979323846

// ---- units and the up axis ----------------------------------------------------

float AgesSkyWorldToKm()     { return AgesSky.view.up.w; }
float AgesSkyKmToWorld()     { return AgesSky.view.units.x; }
float AgesSkyWorldToMeters() { return AgesSky.view.units.y; }
float AgesSkyMetersToWorld() { return AgesSky.view.units.z; }

float3 AgesSkyUp() { return AgesSky.view.up.xyz; }

float3 AgesSkyCameraPosition() { return AgesSky.view.camera_position.xyz; }

// Height of a camera-relative point above the world origin plane, host units.
float AgesSkyHeight(float3 positionCR)
{
    return dot(positionCR + AgesSkyCameraPosition(), AgesSkyUp());
}

// ---- texture coordinates --------------------------------------------------------

float2 AgesSkyPixelToViewportUv(float2 pixel)
{
    return pixel * AgesSky.view.viewport.zw;
}

float2 AgesSkyViewportUvToBufferUv(float2 uv)
{
    return uv * AgesSky.view.viewport.xy * AgesSky.view.buffer.zw;
}

float2 AgesSkyUvToNdc(float2 uv)
{
    float2 ndc = uv * 2.0 - 1.0;
    ndc.y *= AgesSky.view.exposure.w;
    return ndc;
}

float2 AgesSkyNdcToUv(float2 ndc)
{
    ndc.y *= AgesSky.view.exposure.w;
    return ndc * 0.5 + 0.5;
}

// ---- depth ----------------------------------------------------------------------

bool AgesSkyDepthIsZeroToOne() { return (AgesSky.view.frame.z & AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE) != 0; }
bool AgesSkyIsReversedZ()      { return (AgesSky.view.frame.z & AGES_SKY_CLIP_REVERSED_Z) != 0; }
bool AgesSkyIsOrthographic()   { return AgesSky.view.view_forward.w != 0.0; }

// "Raw" depth is the value in the depth texture, always 0..1.
float AgesSkyRawDepthToNdc(float raw) { return AgesSkyDepthIsZeroToOne() ? raw : raw * 2.0 - 1.0; }
float AgesSkyNdcToRawDepth(float ndc) { return AgesSkyDepthIsZeroToOne() ? ndc : ndc * 0.5 + 0.5; }

float AgesSkyFarRawDepth()  { return AgesSkyNdcToRawDepth(AgesSky.view.exposure.z); }
float AgesSkyNearRawDepth() { return AgesSkyIsReversedZ() ? 1.0 : 0.0; }

bool AgesSkyIsFarDepth(float raw)
{
    return AgesSkyIsReversedZ() ? raw <= AgesSkyFarRawDepth() : raw >= AgesSkyFarRawDepth();
}

// The nearer of two raw depths, and the further one.
float AgesSkyCloserDepth(float a, float b)  { return AgesSkyIsReversedZ() ? max(a, b) : min(a, b); }
float AgesSkyFurtherDepth(float a, float b) { return AgesSkyIsReversedZ() ? min(a, b) : max(a, b); }

// Camera-relative position from viewport UV and raw depth. `clipToCr` is
// AgesSky.view.clip_to_cr for pixels of this frame's (jittered) depth buffer.
float3 AgesSkyPositionFromDepth(float2 viewportUv, float raw, float4x4 clipToCr)
{
    float4 h = mul(clipToCr, float4(AgesSkyUvToNdc(viewportUv), AgesSkyRawDepthToNdc(raw), 1.0));
    return h.xyz / h.w;
}

float3 AgesSkyPositionFromDepth(float2 viewportUv, float raw)
{
    return AgesSkyPositionFromDepth(viewportUv, raw, AgesSky.view.clip_to_cr);
}

// The view ray through a viewport UV, camera-relative. Perspective rays start at
// the camera; orthographic rays start on the near plane.
void AgesSkyViewRay(float2 viewportUv, out float3 originCR, out float3 direction)
{
    float3 onNearPlane = AgesSkyPositionFromDepth(viewportUv, AgesSkyNearRawDepth());
    if (AgesSkyIsOrthographic())
    {
        originCR = onNearPlane;
        direction = AgesSky.view.view_forward.xyz;
    }
    else
    {
        originCR = 0.0;
        direction = normalize(onNearPlane);
    }
}

// Distance along the view axis, host units.
float AgesSkyViewDepth(float3 positionCR)
{
    return dot(positionCR, AgesSky.view.view_forward.xyz);
}

// ---- exposure -------------------------------------------------------------------

float AgesSkyPreExposure()         { return AgesSky.view.exposure.x; }
float AgesSkyOneOverPreExposure()  { return AgesSky.view.exposure.y; }

#endif
