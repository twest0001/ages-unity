// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Override shader: draws the opaque scene once more and writes what the
// screen-space effects need, keeping each material's colour, smoothness and
// metallic values.
Shader "Hidden/AGES/ScreenSpace/Surface"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            ZWrite On ZTest LEqual Cull Back
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile_instancing

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

            CBUFFER_START(UnityPerMaterial)
                float4 _BaseMap_ST;
                half4 _BaseColor;
                half _Smoothness;
                half _Metallic;
            CBUFFER_END
            TEXTURE2D(_BaseMap);
            SAMPLER(sampler_BaseMap);
            float4x4 _AgesSSWorldToView; // rotation only is used; z forward

            struct Attributes { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct Varyings { float4 positionCS : SV_POSITION; float3 positionWS : TEXCOORD0; float3 normalWS : TEXCOORD1; float2 uv : TEXCOORD2; };

            Varyings Vert(Attributes input)
            {
                UNITY_SETUP_INSTANCE_ID(input);
                Varyings o;
                o.positionWS = TransformObjectToWorld(input.position.xyz);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.normalWS = TransformObjectToWorldNormal(input.normal);
                o.uv = TRANSFORM_TEX(input.uv, _BaseMap);
                return o;
            }

            struct Output { float4 normalRoughness : SV_Target0; float4 specular : SV_Target1; float4 environment : SV_Target2; float4 baseColor : SV_Target3; };

            Output Frag(Varyings i)
            {
                float3 normal = normalize(i.normalWS);
                float roughness = saturate(1.0 - _Smoothness);
                half3 albedo = SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, i.uv).rgb * _BaseColor.rgb;
                float3 view = GetWorldSpaceNormalizeViewDir(i.positionWS);

                Output o;
                o.normalRoughness = float4(normalize(mul((float3x3)_AgesSSWorldToView, normal)), roughness);
                o.specular = float4(lerp(float3(0.04, 0.04, 0.04), albedo, _Metallic), 1.0);
                o.environment = float4(GlossyEnvironmentReflection(reflect(-view, normal), roughness, 1.0), 1.0);
                o.baseColor = float4(albedo * (1.0 - _Metallic), 1.0);
                return o;
            }
            ENDHLSL
        }
    }
}
