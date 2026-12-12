// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reads the GPU distance field at up to 64 points, one point per output pixel.
Shader "Hidden/AGES/Samples/Distance Field Probe"
{
    SubShader
    {
        Pass
        {
            ZTest Always ZWrite Off Cull Off
            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex Vert
            #pragma fragment Frag

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.twest.ages.sdf/ShaderLibrary/ages_sdf_sample.hlsl"

            float4 _ProbePoints[64];

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4(float2((id << 1) & 2, id & 2) * 2.0f - 1.0f, 0, 1);
            }

            float4 Frag(float4 position : SV_Position) : SV_Target
            {
                return AgesSdfSampleGlobal(_ProbePoints[(uint)position.x].xyz);
            }
            ENDHLSL
        }
    }
}
