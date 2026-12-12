// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writes the library's page-table records: one instanced quad each, drawn into
// the mip being updated.
Shader "Hidden/AGES/Virtual Texture/Page Table"
{
    SubShader
    {
        Pass
        {
            Cull Off
            ZWrite Off
            ZTest Always

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            // UNITY_UV_STARTS_AT_TOP
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #define AGES_VT_UV_STARTS_AT_TOP UNITY_UV_STARTS_AT_TOP
            #include "Packages/com.twest.ages.vt/Shaders/EpicDerived/AgesVtPageTableUpdate.hlsl"

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                nointerpolation uint value : TEXCOORD0;
            };

            Varyings Vert(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
            {
                Varyings o;
                AgesVtPageTableVertex(vertexID, instanceID, o.positionCS, o.value);
                return o;
            }

            uint Frag(Varyings input) : SV_Target { return input.value; }
            ENDHLSL
        }
    }
}
