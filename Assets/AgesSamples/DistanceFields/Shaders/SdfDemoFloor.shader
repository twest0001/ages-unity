// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A lit floor that draws distance rings from the global distance field.
Shader "AGES/Samples/Distance Field Floor"
{
    Properties
    {
        _Rings ("Ring strength", Range(0, 1)) = 1
    }
    SubShader
    {
        Tags { "RenderType" = "Opaque" "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            Tags { "LightMode" = "UniversalForward" }
            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.twest.ages.sdf/ShaderLibrary/ages_sdf_sample.hlsl"

            float _Rings;

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
            };

            Varyings Vert(float4 positionOS : POSITION)
            {
                Varyings o;
                o.positionWS = TransformObjectToWorld(positionOS.xyz);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                return o;
            }

            half4 Frag(Varyings i) : SV_Target
            {
                const Light light = GetMainLight(TransformWorldToShadowCoord(i.positionWS));
                const float3 up = float3(0, 1, 0);
                float3 albedo = float3(0.23f, 0.24f, 0.26f);
                float3 glow = 0;

                // Distance to the nearest object, a little above the floor.
                const float d = AgesSdfSampleGlobal(i.positionWS + up * 0.12f);
                // Below the largest distance the 8 m clipmap can hold (about 1 m), so
                // that no tint or edge shows where one clipmap hands over to the next.
                const float range = 0.95f, spacing = 0.16f;
                if (d < range)
                {
                    const float fade = saturate(1.0f - d / range);
                    const float cell = d / spacing;
                    const float width = max(fwidth(cell), 1e-4f);
                    const float lineAt = 1.0f - saturate(abs(frac(cell - 0.5f) - 0.5f) / width - 0.6f);
                    const float3 colour = lerp(float3(0.05f, 0.55f, 0.9f), float3(1.0f, 0.45f, 0.05f), saturate(1.0f - d / 0.4f));
                    glow = colour * (lineAt * 0.9f + 0.18f) * fade * _Rings;
                }

                const float3 lit = albedo * (light.color * saturate(dot(up, light.direction)) * light.shadowAttenuation + SampleSH(up));
                return half4(lit + glow, 1);
            }
            ENDHLSL
        }
        UsePass "Universal Render Pipeline/Lit/DepthOnly"
    }
}
