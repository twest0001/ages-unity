// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The surface for the sampling and resolve kernels, loaded from the URP Deferred /
// Deferred+ GBuffer.
#ifndef AGES_ML_SURFACE_URP_HLSL
#define AGES_ML_SURFACE_URP_HLSL

#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/GBufferCommon.hlsl"
#include "Packages/com.twest.ages.manylight/ShaderLibrary/ages_manylight_surface.hlsl"

Texture2D<float4> _GBuffer0; // base colour, material flags
Texture2D<float4> _GBuffer1; // specular colour or metallic, occlusion
Texture2D<float4> _GBuffer2; // world normal, smoothness
Texture2D<float>  _CameraDepthTexture;

// _GBuffer2.xyz is in Unity world space, which is also the library's space here.
AgesMLSurface AgesMLLoadSurface(uint2 pixel)
{
    AgesMLSurface s = (AgesMLSurface)0;
    float depth = _CameraDepthTexture[pixel].x;
    s.valid = (AgesML_Counts.z & AGES_ML_CLIP_REVERSED_Z) ? depth > 0.0 : depth < 1.0;
    if (s.valid)
    {
        float4 g0 = _GBuffer0[pixel];
        float4 g1 = _GBuffer1[pixel];
        float4 g2 = _GBuffer2[pixel];
        uint materialFlags = UnpackGBufferMaterialFlags(g0.a);

        s.positionCr = AgesMLPositionFromDepth(pixel, depth);
        s.viewDepth = dot(s.positionCr, AgesML_CameraForwardNear.xyz);
        s.normal = normalize(UnpackGBufferNormal(g2.rgb));
        s.roughness = 1.0 - g2.a;
        if (materialFlags & kMaterialFlagSpecularSetup)
        {
            s.f0 = g1.rgb;
            s.diffuseColor = g0.rgb * (1.0 - max(max(g1.r, g1.g), g1.b));
        }
        else
        {
            float metallic = g1.r;
            s.f0 = lerp(float3(0.04, 0.04, 0.04), g0.rgb, metallic);
            s.diffuseColor = g0.rgb * (0.96 * (1.0 - metallic));
        }
        if (materialFlags & kMaterialFlagSpecularHighlightsOff) s.f0 = 0.0;
        s.layerMask = 0xFFFFu;
    }
    return s;
}

#endif
