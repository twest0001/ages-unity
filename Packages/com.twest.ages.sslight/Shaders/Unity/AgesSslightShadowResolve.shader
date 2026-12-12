// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The sun's cascade shadow times the screen-space contact term, written where URP
// reads screen-space main light shadows.
Shader "Hidden/AGES/ScreenSpace/ShadowResolve"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            ZWrite Off ZTest Always Cull Off
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"

            Texture2D<float> _AgesSSDepth;
            Texture2D<float> _AgesSSContactShadow;
            float4x4 _AgesSSClipToWorld;

            float4 Vert(uint id : SV_VertexID) : SV_POSITION { return GetFullScreenTriangleVertexPosition(id); }

            float4 Frag(float4 positionCS : SV_POSITION) : SV_Target
            {
                int3 pixel = int3(positionCS.xy, 0);
                float depth = _AgesSSDepth.Load(pixel);
                if (depth == UNITY_RAW_FAR_CLIP_VALUE)
                    return 1.0;
                float2 size;
                _AgesSSDepth.GetDimensions(size.x, size.y);
                float2 ndc = positionCS.xy / size * 2.0 - 1.0;
            #if UNITY_UV_STARTS_AT_TOP
                ndc.y = -ndc.y;
            #endif
                float4 world = mul(_AgesSSClipToWorld, float4(ndc, depth, 1.0));
                float3 positionWS = world.xyz / world.w;
                float sun = MainLightRealtimeShadow(TransformWorldToShadowCoord(positionWS));
                return sun * _AgesSSContactShadow.Load(pixel);
            }
            ENDHLSL
        }
    }
}
