// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: multiplies the denoised lighting by the surface and adds it to
// the camera colour, before transparents.
Shader "Hidden/AGES/ManyLight/Composite"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            ZWrite Off ZTest Always Cull Off
            Blend One One
            ColorMask RGB

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _GBUFFER_NORMALS_OCT

            #include "Packages/com.twest.ages.manylight/Shaders/Unity/AgesMLSurfaceURP.hlsl"

            Texture2D<float3> _AgesMLFilteredDiffuse;
            Texture2D<float3> _AgesMLFilteredSpecular;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                float2 uv = float2((id << 1) & 2, id & 2);
                return float4(uv * 2.0 - 1.0, UNITY_NEAR_CLIP_VALUE, 1.0);
            }

            float4 Frag(float4 position : SV_Position) : SV_Target
            {
                uint2 pixel = uint2(position.xy);
                AgesMLSurface s = AgesMLLoadSurface(pixel);
                if (!s.valid)
                    discard;
                float3 V = normalize(-s.positionCr);
                float3 diffuseFactor;
                float3 specularFactor;
                AgesMLModulationFactors(s, saturate(dot(s.normal, V)), diffuseFactor, specularFactor);
                float3 lighting = _AgesMLFilteredDiffuse[pixel] * diffuseFactor
                                + _AgesMLFilteredSpecular[pixel] * specularFactor;
                return float4(lighting / max(AgesML_Sampling.w, 1e-6), 0.0);
            }
            ENDHLSL
        }

        // Debug views, drawn over the camera colour.
        Pass
        {
            ZWrite Off ZTest Always Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _GBUFFER_NORMALS_OCT

            #include "Packages/com.twest.ages.manylight/Shaders/Unity/AgesMLSurfaceURP.hlsl"

            StructuredBuffer<uint> _AgesMLCells;
            Texture2D<float> _AgesMLConfidence;
            Texture2D<uint> _AgesMLFrameCount;
            int _AgesMLDebugView;   // 1 lights per cell, 2 confidence, 3 accumulated frames

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                float2 uv = float2((id << 1) & 2, id & 2);
                return float4(uv * 2.0 - 1.0, UNITY_NEAR_CLIP_VALUE, 1.0);
            }

            // Blue through green to red.
            float3 Heat(float x)
            {
                x = saturate(x);
                return saturate(float3(2.0 * x - 1.0, 1.0 - abs(2.0 * x - 1.0), 1.0 - 2.0 * x));
            }

            float4 Frag(float4 position : SV_Position) : SV_Target
            {
                uint2 pixel = uint2(position.xy);
                AgesMLSurface s = AgesMLLoadSurface(pixel);
                if (!s.valid)
                    discard;
                if (_AgesMLDebugView == 2)
                    return float4(Heat(_AgesMLConfidence[pixel]), 1.0);
                if (_AgesMLDebugView == 3)
                {
                    float frames = _AgesMLFrameCount[pixel] / 8.0;
                    return float4(Heat(frames / max(AgesML_Temporal.y, 1.0)), 1.0);
                }
                // Same cell the sampler reads.
                uint2 xy = min(pixel / uint(AgesML_GridZ.x), AgesML_Grid.xy - 1u);
                float slice = floor(log2(max(s.viewDepth, 1e-6)) * AgesML_GridZ.y + AgesML_GridZ.z);
                uint z = uint(clamp(slice, 0.0, float(AgesML_Grid.z - 1u)));
                uint count = _AgesMLCells[((z * AgesML_Grid.y + xy.y) * AgesML_Grid.x + xy.x) * AgesML_Grid.w];
                float full = count / max(AgesML_GridZ.w, 1.0);
                float3 color = count >= uint(AgesML_GridZ.w) ? float3(1.0, 1.0, 1.0) : Heat(full);
                return float4(count == 0u ? 0.0 : color, 1.0);
            }
            ENDHLSL
        }
    }
}
