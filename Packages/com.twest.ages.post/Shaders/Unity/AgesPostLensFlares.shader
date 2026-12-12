// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Passes: 0 quarter-resolution downsample (ours), 1 aperture blur, 2 ghosts.
// The flare maths is in the EpicDerived include. Not compiled or run yet.
Shader "Hidden/AGES/Post/LensFlares"
{
    SubShader
    {
        ZWrite Off
        ZTest Always
        Cull Off

        HLSLINCLUDE
        #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
        #include "../EpicDerived/AgesPostLensFlares.hlsl"
        ENDHLSL

        Pass
        {
            Name "Downsample"
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vertex
            #pragma fragment Fragment

            float4 Vertex(uint vertex : SV_VertexID) : SV_Position
            {
                return GetFullScreenTriangleVertexPosition(vertex);
            }

            // Four bilinear taps cover the 4x4 source pixels of one output pixel.
            float4 Fragment(float4 position : SV_Position) : SV_Target
            {
                const float2 texel = view_view_size.zw;
                const float2 uv = position.xy * 4.0f * texel;
                float4 sum = 0.0f;
                sum += _AgesPostFlareSource.SampleLevel(sampler_LinearClamp, uv + float2(-1.0f, -1.0f) * texel, 0);
                sum += _AgesPostFlareSource.SampleLevel(sampler_LinearClamp, uv + float2(1.0f, -1.0f) * texel, 0);
                sum += _AgesPostFlareSource.SampleLevel(sampler_LinearClamp, uv + float2(-1.0f, 1.0f) * texel, 0);
                sum += _AgesPostFlareSource.SampleLevel(sampler_LinearClamp, uv + float2(1.0f, 1.0f) * texel, 0);
                return sum * 0.25f;
            }
            ENDHLSL
        }

        Pass
        {
            Name "Blur"
            Blend One One
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex AgesPostFlareBlurVertex
            #pragma fragment AgesPostFlareBlurFragment
            ENDHLSL
        }

        Pass
        {
            Name "Ghosts"
            Blend One One
            ColorMask RGB
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex AgesPostFlareCompositeVertex
            #pragma fragment AgesPostFlareCompositeFragment
            ENDHLSL
        }
    }
}
