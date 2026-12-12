// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// URP lit shader for WindFoliageRenderer: skinned from the wind bone buffer, drawn indirectly.
Shader "AGES/Wind/Foliage Lit"
{
    Properties
    {
        _BaseMap ("Base Map", 2D) = "white" {}
        _BaseColor ("Base Colour", Color) = (0.35, 0.55, 0.25, 1)
        _Cutoff ("Alpha Cutoff", Range(0, 1)) = 0.33
        _Smoothness ("Smoothness", Range(0, 1)) = 0.2
    }

    HLSLINCLUDE
    #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
    #define UNITY_INDIRECT_DRAW_ARGS IndirectDrawIndexedArgs
    #include "UnityIndirect.cginc"
    #include "../ShaderLibrary/ages_wind_skin.hlsl"

    TEXTURE2D(_BaseMap);
    SAMPLER(sampler_BaseMap);
    CBUFFER_START(UnityPerMaterial)
        float4 _BaseMap_ST;
        half4 _BaseColor;
        half _Cutoff;
        half _Smoothness;
    CBUFFER_END

    struct Attributes
    {
        float4 positionOS : POSITION;
        float3 normalOS : NORMAL;
        float2 uv : TEXCOORD0;
        float4 boneIndices : TEXCOORD3;
        float4 boneWeights : TEXCOORD4;
    };

    struct Skinned
    {
        float3 positionWS;
        float3 previousPositionWS;
        float3 normalWS;
    };

    Skinned Skin(Attributes input, uint svInstanceID)
    {
        InitIndirectDrawArgs(0);
        AgesWindInstanceData instance = _AgesWindInstances[GetIndirectInstanceID(svInstanceID)];
        uint offset = instance.boneOffset;
        float3 position = AgesWindSkinPosition(_AgesWindBones, offset, input.boneIndices, input.boneWeights, input.positionOS.xyz);
        float3 previous = AgesWindSkinPosition(_AgesWindPreviousBones, offset, input.boneIndices, input.boneWeights, input.positionOS.xyz);
        float3 normal = AgesWindSkinDirection(_AgesWindBones, offset, input.boneIndices, input.boneWeights, input.normalOS);
        Skinned result;
        result.positionWS = mul(instance.objectToWorld, float4(position, 1)).xyz;
        result.previousPositionWS = mul(instance.objectToWorld, float4(previous, 1)).xyz;
        result.normalWS = normalize(mul((float3x3)instance.objectToWorld, normal));
        return result;
    }

    void Clip(float2 uv)
    {
        clip(SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, uv).a * _BaseColor.a - _Cutoff);
    }
    ENDHLSL

    SubShader
    {
        Tags { "RenderType" = "TransparentCutout" "Queue" = "AlphaTest" "RenderPipeline" = "UniversalPipeline" }
        Cull Off

        Pass
        {
            Name "ForwardLit"
            Tags { "LightMode" = "UniversalForward" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fog
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float2 uv : TEXCOORD0;
                float3 positionWS : TEXCOORD1;
                float3 normalWS : TEXCOORD2;
                half fog : TEXCOORD3;
            };

            Varyings Vert(Attributes input, uint id : SV_InstanceID)
            {
                Skinned s = Skin(input, id);
                Varyings o;
                o.positionWS = s.positionWS;
                o.positionCS = TransformWorldToHClip(s.positionWS);
                o.normalWS = s.normalWS;
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                o.fog = ComputeFogFactor(o.positionCS.z);
                return o;
            }

            half4 Frag(Varyings i, bool front : SV_IsFrontFace) : SV_Target
            {
                half4 albedo = SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, i.uv) * _BaseColor;
                clip(albedo.a - _Cutoff);
                float3 normal = normalize(front ? i.normalWS : -i.normalWS);
                Light light = GetMainLight(TransformWorldToShadowCoord(i.positionWS));
                half3 diffuse = light.color * (saturate(dot(normal, light.direction)) * light.shadowAttenuation);
                half3 colour = albedo.rgb * (diffuse + SampleSH(normal));
                return half4(MixFog(colour, i.fog), 1);
            }
            ENDHLSL
        }

        Pass
        {
            Name "ShadowCaster"
            Tags { "LightMode" = "ShadowCaster" }
            ZWrite On
            ColorMask 0
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile_vertex _ _CASTING_PUNCTUAL_LIGHT_SHADOW
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"

            float3 _LightDirection;
            float3 _LightPosition;

            struct Varyings { float4 positionCS : SV_POSITION; float2 uv : TEXCOORD0; };

            Varyings Vert(Attributes input, uint id : SV_InstanceID)
            {
                Skinned s = Skin(input, id);
            #if _CASTING_PUNCTUAL_LIGHT_SHADOW
                float3 toLight = normalize(_LightPosition - s.positionWS);
            #else
                float3 toLight = _LightDirection;
            #endif
                Varyings o;
                o.positionCS = ApplyShadowClamping(TransformWorldToHClip(ApplyShadowBias(s.positionWS, s.normalWS, toLight)));
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                return o;
            }

            half4 Frag(Varyings i) : SV_Target { Clip(i.uv); return 0; }
            ENDHLSL
        }

        Pass
        {
            Name "DepthOnly"
            Tags { "LightMode" = "DepthOnly" }
            ZWrite On
            ColorMask R
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag

            struct Varyings { float4 positionCS : SV_POSITION; float2 uv : TEXCOORD0; };

            Varyings Vert(Attributes input, uint id : SV_InstanceID)
            {
                Skinned s = Skin(input, id);
                Varyings o;
                o.positionCS = TransformWorldToHClip(s.positionWS);
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                return o;
            }

            half Frag(Varyings i) : SV_Target { Clip(i.uv); return i.positionCS.z; }
            ENDHLSL
        }

        Pass
        {
            Name "DepthNormals"
            Tags { "LightMode" = "DepthNormals" }
            ZWrite On
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag

            struct Varyings { float4 positionCS : SV_POSITION; float2 uv : TEXCOORD0; float3 normalWS : TEXCOORD1; };

            Varyings Vert(Attributes input, uint id : SV_InstanceID)
            {
                Skinned s = Skin(input, id);
                Varyings o;
                o.positionCS = TransformWorldToHClip(s.positionWS);
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                o.normalWS = s.normalWS;
                return o;
            }

            half4 Frag(Varyings i, bool front : SV_IsFrontFace) : SV_Target
            {
                Clip(i.uv);
                return half4(normalize(front ? i.normalWS : -i.normalWS), 0);
            }
            ENDHLSL
        }

        Pass
        {
            Name "MotionVectors"
            Tags { "LightMode" = "MotionVectors" }
            ColorMask RG
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag


            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float2 uv : TEXCOORD0;
                float4 current : TEXCOORD1;
                float4 previous : TEXCOORD2;
            };

            Varyings Vert(Attributes input, uint id : SV_InstanceID)
            {
                Skinned s = Skin(input, id);
                Varyings o;
                o.positionCS = TransformWorldToHClip(s.positionWS);
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                o.current = mul(_NonJitteredViewProjMatrix, float4(s.positionWS, 1));
                o.previous = mul(_PrevViewProjMatrix, float4(s.previousPositionWS, 1));
                return o;
            }

            half4 Frag(Varyings i) : SV_Target
            {
                Clip(i.uv);
                float2 velocity = i.current.xy / i.current.w - i.previous.xy / i.previous.w;
            #if UNITY_UV_STARTS_AT_TOP
                velocity.y = -velocity.y;
            #endif
                return half4(velocity * 0.5, 0, 0);
            }
            ENDHLSL
        }
    }
}
