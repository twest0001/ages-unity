// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Per-camera constants of the marking and projection kernels,
// built by Runtime/Gpu/EpicDerived/AgesVsmViewData.cs (same layout, 16 float4 rows).
#ifndef AGES_VSM_VIEW_CONSTANTS_HLSL
#define AGES_VSM_VIEW_CONSTANTS_HLSL

cbuffer _AgesVsmViewConstants
{
    // Row-vector matrices: result = mul(float4(p, 1), M).
    // (pixel x, pixel y, device depth) -> translated world.
    float4 _AgesVsmSvPositionToTranslatedWorld[4];
    // translated world -> (pixel x * w, pixel y * w, device depth * w, w).
    float4 _AgesVsmTranslatedWorldToSvPosition[4];
    float4 _AgesVsmViewPreViewHigh;     // xyz, w = radius of a pixel at unit depth scale
    float4 _AgesVsmViewPreViewLow;      // xyz, w = depth scale per unit of linear depth
    float4 _AgesVsmViewForward;         // xyz, w = constant depth scale
    float4 _AgesVsmViewSize;            // width, height, 1 / width, 1 / height
    uint4  _AgesVsmViewRect;            // min x, min y, marking stride x, stride y
    float4 _AgesVsmViewMarking;         // dilation directional, dilation local, cull backfacing, mark coarse local
    uint4  _AgesVsmViewLightCounts;     // directional, local, projection debug mode, frame index
    // Normal bias: x = smallest length, y = 1 / P00 per unit of camera distance (perspective),
    // z = 1 / P00 constant (orthographic), w = 1 / P11 (screen ray length).
    float4 _AgesVsmViewBias;
};

float3 AgesVsmSvPositionToTranslatedWorld(float2 svPositionXy, float deviceZ)
{
    const float4 h = mul(float4(svPositionXy, deviceZ, 1.0f), float4x4(
        _AgesVsmSvPositionToTranslatedWorld[0], _AgesVsmSvPositionToTranslatedWorld[1],
        _AgesVsmSvPositionToTranslatedWorld[2], _AgesVsmSvPositionToTranslatedWorld[3]));
    return h.xyz / h.w;
}

float4 AgesVsmTranslatedWorldToSvPositionH(float3 translatedWorld)
{
    return mul(float4(translatedWorld, 1.0f), float4x4(
        _AgesVsmTranslatedWorldToSvPosition[0], _AgesVsmTranslatedWorldToSvPosition[1],
        _AgesVsmTranslatedWorldToSvPosition[2], _AgesVsmTranslatedWorldToSvPosition[3]));
}

// Linear distance along the view direction (the camera is the translated origin).
float AgesVsmViewDepth(float3 translatedWorld)
{
    return dot(translatedWorld, _AgesVsmViewForward.xyz);
}

float AgesVsmViewPixelRadiusWorld(float sceneDepth)
{
    return (sceneDepth * _AgesVsmViewPreViewLow.w + _AgesVsmViewForward.w) * _AgesVsmViewPreViewHigh.w;
}

#endif // AGES_VSM_VIEW_CONSTANTS_HLSL
