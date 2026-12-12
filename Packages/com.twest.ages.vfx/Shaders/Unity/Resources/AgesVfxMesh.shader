// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Unlit particle meshes read from the AGES particle buffer.
Shader "AGES/VFX/Mesh"
{
    Properties
    {
        [MainTexture] _BaseMap ("Texture", 2D) = "white" {}
        [MainColor] [HDR] _BaseColor ("Color", Color) = (1, 1, 1, 1)
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Geometry" "RenderType" = "Opaque" }
        Pass
        {
            Tags { "LightMode" = "UniversalForward" }

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.twest.ages.vfx/ShaderLibrary/ages_vfx_records.hlsl"

            StructuredBuffer<AgesVfxParticle> _AgesVfxParticles;
            uint _AgesVfxFirst;

            TEXTURE2D(_BaseMap);
            SAMPLER(sampler_BaseMap);
            float4 _BaseColor;

            struct Attributes
            {
                float3 positionOS : POSITION;
                float2 uv : TEXCOORD0;
            };

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
            };

            float3 Rotate(float4 q, float3 v)
            {
                float3 t = 2.0 * cross(q.xyz, v);
                return v + q.w * t + cross(q.xyz, t);
            }

            Varyings Vert(Attributes input, uint instance : SV_InstanceID)
            {
                AgesVfxParticle p = _AgesVfxParticles[_AgesVfxFirst + instance];
                Varyings o;
                o.positionCS = TransformWorldToHClip(p.position + Rotate(p.orientation, input.positionOS * p.mesh_scale));
                o.color = p.color;
                o.uv = input.uv;
                return o;
            }

            float4 Frag(Varyings i) : SV_Target
            {
                return SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, i.uv) * _BaseColor * i.color;
            }
            ENDHLSL
        }
    }
}
