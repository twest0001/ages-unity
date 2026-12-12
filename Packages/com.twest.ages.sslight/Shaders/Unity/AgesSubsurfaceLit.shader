// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// A plain lit surface that scatters under its skin. The colour pass shades it as
// usual; the AgesSssDiffuse pass writes the same diffuse light apart from albedo
// and specular, which the renderer feature blurs and puts back.
Shader "AGES/Subsurface Lit"
{
    Properties
    {
        _BaseColor("Base Color", Color) = (0.8, 0.6, 0.5, 1)
        _BaseMap("Base Map", 2D) = "white" {}
        _Smoothness("Smoothness", Range(0, 1)) = 0.45
        _Metallic("Metallic", Range(0, 1)) = 0
        [HideInInspector] _AgesSssProfile("Profile index / 255", Float) = 0
        [HideInInspector] _AgesSssStrength("Strength", Float) = 1
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Opaque" }

        HLSLINCLUDE
        #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
        #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

        CBUFFER_START(UnityPerMaterial)
            float4 _BaseMap_ST;
            half4 _BaseColor;
            half _Smoothness;
            half _Metallic;
            float _AgesSssProfile;
            float _AgesSssStrength;
        CBUFFER_END
        TEXTURE2D(_BaseMap);
        SAMPLER(sampler_BaseMap);

        struct Attributes { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; };
        struct Varyings { float4 positionCS : SV_POSITION; float3 positionWS : TEXCOORD0; float3 normalWS : TEXCOORD1; float2 uv : TEXCOORD2; };

        Varyings Vert(Attributes input)
        {
            Varyings o;
            o.positionWS = TransformObjectToWorld(input.position.xyz);
            o.positionCS = TransformWorldToHClip(o.positionWS);
            o.normalWS = TransformObjectToWorldNormal(input.normal);
            o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
            return o;
        }

        // Sun plus ambient, without albedo.
        float3 Diffuse(Varyings i, float3 normal, out Light sun, out float shadowed)
        {
            float2 screen = GetNormalizedScreenSpaceUV(i.positionCS);
        #if defined(_MAIN_LIGHT_SHADOWS_SCREEN)
            float4 shadowCoord = float4(screen, 0.0, 1.0);
        #else
            float4 shadowCoord = TransformWorldToShadowCoord(i.positionWS);
        #endif
            sun = GetMainLight(shadowCoord);
            float direct = 1.0, indirect = 1.0;
        #if defined(_SCREEN_SPACE_OCCLUSION)
            AmbientOcclusionFactor ao = GetScreenSpaceAmbientOcclusion(screen);
            direct = ao.directAmbientOcclusion;
            indirect = ao.indirectAmbientOcclusion;
        #endif
            shadowed = sun.shadowAttenuation * direct;
            return sun.color * (saturate(dot(normal, sun.direction)) * shadowed) + max(SampleSH(normal), 0.0) * indirect;
        }
        ENDHLSL

        Pass
        {
            Name "Forward"
            Tags { "LightMode" = "UniversalForward" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _SCREEN_SPACE_OCCLUSION

            float4 Frag(Varyings i) : SV_Target
            {
                float3 normal = normalize(i.normalWS);
                Light sun;
                float shadowed;
                float3 diffuse = Diffuse(i, normal, sun, shadowed);
                half3 albedo = SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, i.uv).rgb * _BaseColor.rgb;

                BRDFData brdf;
                half alpha = 1.0;
                InitializeBRDFData(albedo, _Metallic, half3(0, 0, 0), _Smoothness, alpha, brdf);
                float3 view = GetWorldSpaceNormalizeViewDir(i.positionWS);
                float3 specular = brdf.specular * DirectBRDFSpecular(brdf, normal, sun.direction, view)
                                  * sun.color * (saturate(dot(normal, sun.direction)) * shadowed);
                return float4(diffuse * albedo + specular, 1.0);
            }
            ENDHLSL
        }

        Pass
        {
            Name "AgesSssDiffuse"
            Tags { "LightMode" = "AgesSssDiffuse" }
            ZWrite Off ZTest LEqual
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _SCREEN_SPACE_OCCLUSION

            struct Output { float4 diffuse : SV_Target0; float4 data : SV_Target1; };

            Output Frag(Varyings i)
            {
                Light sun;
                float shadowed;
                Output o;
                o.diffuse = float4(Diffuse(i, normalize(i.normalWS), sun, shadowed), 1.0);
                o.data = float4(_AgesSssProfile, _AgesSssStrength, 0.0, 0.0);
                return o;
            }
            ENDHLSL
        }

        UsePass "Universal Render Pipeline/Lit/ShadowCaster"
        UsePass "Universal Render Pipeline/Lit/DepthOnly"
        UsePass "Universal Render Pipeline/Lit/DepthNormals"
    }
}
