// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The two full-screen passes over the opaque scene: the sky where depth is far,
// then aerial perspective, height fog, volumetric fog and local fog volumes.
Shader "Hidden/AGES/Sky/Composite"
{
    Properties
    {
        [HideInInspector] _AgesSkySrcBlend ("", Float) = 1
        [HideInInspector] _AgesSkyDstBlend ("", Float) = 0
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        ZTest Always
        ZWrite Off
        Cull Off
        ColorMask RGB

        Pass
        {
            Name "AgesSkySky"
            // One Zero replaces the skybox; One SrcAlpha keeps it behind the sky.
            Blend [_AgesSkySrcBlend] [_AgesSkyDstBlend]

            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex AgesSkyFullscreenVS
            #pragma fragment AgesSkySkyPS
            // Fragment only: the full-screen vertex shader reads neither (one vertex variant instead of four).
            #pragma multi_compile_fragment _ AGES_SKY_SECOND_LIGHT
            #pragma multi_compile_fragment _ AGES_SKY_UNITY_NO_FAST_SKY
            #pragma multi_compile_fragment _ AGES_SKY_UNITY_SHADOWS
            #pragma multi_compile_fragment _ AGES_SKY_PER_PIXEL_NOISE

            #ifdef AGES_SKY_UNITY_NO_FAST_SKY
            #define AGES_SKY_FAST_SKY 0
            #endif

            #include "AgesSkyUnityHooks.hlsl"
            #include "../EpicDerived/Atmosphere/AgesSkyAtmosphereSky.hlsl"
            ENDHLSL
        }

        Pass
        {
            Name "AgesSkyFog"
            Blend One SrcAlpha

            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex AgesSkyFogVS
            #pragma fragment AgesSkyFogPS
            #pragma multi_compile_fragment _ AGES_SKY_FOG_LOCAL_VOLUMES
            #pragma multi_compile_fragment _ AGES_SKY_FOG_MATCHES_VFOG

            #include "AgesSkyUnityHooks.hlsl"
            #if !defined(SHADER_STAGE_VERTEX) // the vertex stage is a full-screen triangle: keep the fog code out of it
            #include "../EpicDerived/Atmosphere/AgesSkyFogComposite.hlsl"
            #endif

            float4 AgesSkyFogVS(uint vertexId : SV_VertexID) : SV_Position
            {
                float2 p = float2(vertexId == 2 ? 3.0 : -1.0, vertexId == 1 ? 3.0 : -1.0);
                return float4(p, 0.5, 1.0);
            }
            ENDHLSL
        }

        Pass
        {
            Name "AgesSkyClouds"
            // rgb luminance over the scene, a the transmittance.
            Blend One SrcAlpha

            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex AgesSkyCloudVS
            #pragma fragment AgesSkyCloudComposePS
            #pragma multi_compile_fragment _ AGES_SKY_FOG_MATCHES_VFOG

            #include "AgesSkyUnityHooks.hlsl"
            // The vertex stage is a full-screen triangle: keep the cloud and fog code out of it. With it in,
            // the build compiled this pass for about ten minutes and once timed out, shipping a player without a sky.
            #if !defined(SHADER_STAGE_VERTEX)
            #include "../EpicDerived/Clouds/AgesSkyCloudCompose.hlsl"
            #endif

            float4 AgesSkyCloudVS(uint vertexId : SV_VertexID) : SV_Position
            {
                float2 p = float2(vertexId == 2 ? 3.0 : -1.0, vertexId == 1 ? 3.0 : -1.0);
                return float4(p, 0.5, 1.0);
            }
            ENDHLSL
        }
    }
}
