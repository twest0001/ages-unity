// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Paints a mesh into virtual-texture pages (pass "AgesVtWrite"). Pages are viewed
// from above the volume; later writers paint over earlier ones by opacity.
Shader "AGES/Virtual Texture/Mesh Writer"
{
    Properties
    {
        _BaseMap ("Base map", 2D) = "white" {}
        _BaseColor ("Base colour", Color) = (1, 1, 1, 1)
        _Roughness ("Roughness", Range(0, 1)) = 0.8
        _Opacity ("Opacity", Range(0, 1)) = 1
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }

        Pass
        {
            Name "AgesVtWrite"
            Tags { "LightMode" = "AgesVtWrite" }
            Cull Off
            ZWrite Off
            ZTest Always
            Blend One OneMinusSrcAlpha

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.twest.ages.vt/Shaders/EpicDerived/AgesVtWritePack.hlsl"

            CBUFFER_START(UnityPerMaterial)
                float4 _BaseMap_ST;
                float4 _BaseColor;
                float _Roughness;
                float _Opacity;
            CBUFFER_END
            TEXTURE2D(_BaseMap);
            SAMPLER(sampler_BaseMap);

            uint _AgesVtWriteContents;
            float3 _AgesVtWriteAxisU, _AgesVtWriteAxisV, _AgesVtWriteAxisUp;
            float2 _AgesVtWriteHeight;   // x = dot(origin, up), y = 1 / height range

            struct Attributes
            {
                float4 positionOS : POSITION;
                float3 normalOS : NORMAL;
                float2 uv : TEXCOORD0;
            };

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 normalWS : TEXCOORD1;
                float2 uv : TEXCOORD2;
            };

            Varyings Vert(Attributes input)
            {
                Varyings o;
                o.positionWS = TransformObjectToWorld(input.positionOS.xyz);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.normalWS = TransformObjectToWorldNormal(input.normalOS);
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                return o;
            }

            void Frag(Varyings input, out float4 o0 : SV_Target0, out float4 o1 : SV_Target1)
            {
                float4 base = SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, input.uv) * _BaseColor;
                float3 n = normalize(input.normalWS);
                AgesVtSurface s;
                s.baseColor = base.rgb;
                s.roughness = _Roughness;
                s.normal = float3(dot(n, _AgesVtWriteAxisU), dot(n, _AgesVtWriteAxisV), dot(n, _AgesVtWriteAxisUp));
                s.opacity = base.a * _Opacity;
                s.height = (dot(input.positionWS, _AgesVtWriteAxisUp) - _AgesVtWriteHeight.x) * _AgesVtWriteHeight.y;
                AgesVtPack(_AgesVtWriteContents, s, o0, o1);
            }
            ENDHLSL
        }
    }
}
