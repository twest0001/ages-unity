// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The underwater pass: when the camera is below the water, everything in the frame
// is seen through the water volume, with the same medium as the surface shader.
Shader "Hidden/AGES/Water/Underwater"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            Name "AgesWaterUnderwater"
            ZWrite Off ZTest Always Cull Off
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

            TEXTURE2D(_AgesWaterSource);
            float4 _AgesWaterScattering;
            float4 _AgesWaterAbsorption;
            float4 _AgesWaterUnderwaterParams; // surface height, max visibility (m), unused, unused

            struct V { float4 positionCS : SV_POSITION; float2 uv : TEXCOORD0; };

            V vert(uint id : SV_VertexID)
            {
                V o;
                o.uv = float2((id << 1) & 2, id & 2);
                o.positionCS = float4(o.uv * 2 - 1, 0, 1);
                o.positionCS.y *= _ProjectionParams.x;
                return o;
            }

            half4 frag(V i) : SV_Target
            {
                float3 color = SAMPLE_TEXTURE2D(_AgesWaterSource, sampler_LinearClamp, i.uv).rgb;
                float rawDepth = SampleSceneDepth(i.uv);
                float eye = LinearEyeDepth(rawDepth, _ZBufferParams);
                float3 world = ComputeWorldSpacePosition(i.uv, rawDepth, UNITY_MATRIX_I_VP);
                float3 camera = GetCameraPositionWS();
                float3 ray = world - camera;
                float distance = min(length(ray), _AgesWaterUnderwaterParams.y);
                #if UNITY_REVERSED_Z
                if (rawDepth <= 0.0) distance = _AgesWaterUnderwaterParams.y; // sky
                #else
                if (rawDepth >= 1.0) distance = _AgesWaterUnderwaterParams.y;
                #endif
                // Only the part of the ray under the surface is in water.
                float3 dir = ray / max(length(ray), 1e-4);
                float rise = dir.y * distance;
                float inWater = rise > 1e-3 ? saturate((_AgesWaterUnderwaterParams.x - camera.y) / rise) : 1.0;
                float travelled = distance * inWater;

                float3 ext = _AgesWaterScattering.rgb + _AgesWaterAbsorption.rgb;
                float3 transmittance = exp(-ext * travelled);
                Light sun = GetMainLight();
                float3 ambient = SampleSH(float3(0, 1, 0)) + sun.color * 0.25;
                float3 inscatter = ambient * _AgesWaterScattering.rgb / max(ext, 1e-4) * 0.3;
                return half4(color * transmittance + inscatter * (1 - transmittance), 1);
            }
            ENDHLSL
        }
    }
}
