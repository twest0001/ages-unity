// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Draws one instance orthographically into a card's atlas rectangle:
// u along axisX, v along axisY, depth 0 at +axisZ to 1 at -axisZ (ages_gi.h).
Shader "Hidden/AGES/GI/CardCapture"
{
    SubShader
    {
        HLSLINCLUDE
        #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"

        struct Targets
        {
            float4 albedo : SV_Target0;
            float4 normal : SV_Target1;
            float4 emissive : SV_Target2;
            float4 depth : SV_Target3;
        };

        float FarZ()
        {
        #if UNITY_REVERSED_Z
            return 0;
        #else
            return 1;
        #endif
        }
        ENDHLSL

        Pass // 0: empty the viewport (a target clear would ignore it)
        {
            Cull Off ZTest Always ZWrite On
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                float2 uv = float2((id << 1) & 2, id & 2);
                return float4(uv * 2 - 1, FarZ(), 1);
            }

            Targets Frag()
            {
                Targets o;
                o.albedo = 0;
                o.normal = float4(0.5, 0.5, 1, 0);
                o.emissive = 0;
                o.depth = 1;
                return o;
            }
            ENDHLSL
        }

        Pass // 1: capture
        {
            Cull Off ZTest LEqual ZWrite On
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag

            float4 _AgesGiCapCenter, _AgesGiCapAxisX, _AgesGiCapAxisY, _AgesGiCapAxisZ; // camera-relative
            float4 _AgesGiCapAlbedo, _AgesGiCapEmission, _AgesGiCapBaseMap_ST;
            float _AgesGiCapTwoSided;
            TEXTURE2D(_AgesGiCapBaseMap); SAMPLER(sampler_AgesGiCapBaseMap);
            TEXTURE2D(_AgesGiCapEmissionMap); SAMPLER(sampler_AgesGiCapEmissionMap);

            struct Input
            {
                float3 position : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
            };

            struct Varyings
            {
                float4 clip : SV_Position;
                float3 normal : TEXCOORD0;
                float2 uv : TEXCOORD1;
                float depth : TEXCOORD2;
            };

            Varyings Vert(Input input)
            {
                // The draw matrix is object to camera-relative world.
                float3 d = TransformObjectToWorld(input.position) - _AgesGiCapCenter.xyz;
                float x = dot(d, _AgesGiCapAxisX.xyz) / max(dot(_AgesGiCapAxisX.xyz, _AgesGiCapAxisX.xyz), 1e-12);
                float y = dot(d, _AgesGiCapAxisY.xyz) / max(dot(_AgesGiCapAxisY.xyz, _AgesGiCapAxisY.xyz), 1e-12);
                float z = dot(d, _AgesGiCapAxisZ.xyz) / max(dot(_AgesGiCapAxisZ.xyz, _AgesGiCapAxisZ.xyz), 1e-12);
                float depth = 0.5 - z * 0.5;

                Varyings o;
                // v = 0 must land on the rectangle's first texel row.
            #if UNITY_UV_STARTS_AT_TOP
                y = -y;
            #endif
            #if UNITY_REVERSED_Z
                o.clip = float4(x, y, 1 - depth, 1);
            #else
                o.clip = float4(x, y, depth * 2 - 1, 1);
            #endif
                o.normal = TransformObjectToWorldNormal(input.normal);
                o.uv = input.uv * _AgesGiCapBaseMap_ST.xy + _AgesGiCapBaseMap_ST.zw;
                o.depth = depth;
                return o;
            }

            Targets Frag(Varyings i)
            {
                float3 n = normalize(i.normal);
                if (dot(n, _AgesGiCapAxisZ.xyz) <= 0)
                {
                    // Back faces by normal, so mirrored instances need no culling change.
                    if (_AgesGiCapTwoSided < 0.5) discard;
                    n = -n;
                }
                Targets o;
                o.albedo = SAMPLE_TEXTURE2D(_AgesGiCapBaseMap, sampler_AgesGiCapBaseMap, i.uv) * _AgesGiCapAlbedo;
                o.normal = float4(n * 0.5 + 0.5, 1);
                o.emissive = float4(SAMPLE_TEXTURE2D(_AgesGiCapEmissionMap, sampler_AgesGiCapEmissionMap, i.uv).rgb
                                    * _AgesGiCapEmission.rgb, 1);
                o.depth = min(i.depth, 0.9999); // 1 means empty
                return o;
            }
            ENDHLSL
        }
    }
}
