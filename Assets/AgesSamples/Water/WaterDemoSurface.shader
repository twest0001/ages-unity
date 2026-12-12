// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Demo-only shading for the sample's surface mesh. Vertex colour: r depth/4 m,
// g flow/3 m/s, b 0.5 + wave height.
Shader "Hidden/AGES/Samples/WaterDemo"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Transparent" "RenderType" = "Transparent" }
        Pass
        {
            Tags { "LightMode" = "UniversalForward" }
            Blend SrcAlpha OneMinusSrcAlpha
            ZWrite Off
            HLSLPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

            struct A { float4 p : POSITION; float3 n : NORMAL; float4 c : COLOR; };
            struct V { float4 p : SV_POSITION; float3 w : TEXCOORD0; float3 n : TEXCOORD1; float4 c : COLOR; };

            V vert(A i)
            {
                V o;
                o.w = TransformObjectToWorld(i.p.xyz);
                o.p = TransformWorldToHClip(o.w);
                o.n = TransformObjectToWorldNormal(i.n);
                o.c = i.c;
                return o;
            }

            // Small ripples for glints only; the waves are in the mesh.
            float3 Ripple(float2 x, float t, float flow)
            {
                float2 g = 0;
                const float2 d[4] = { float2(0.8, 0.6), float2(-0.5, 0.86), float2(0.2, -0.98), float2(-0.95, -0.3) };
                for (int k = 0; k < 4; ++k)
                {
                    float f = 3.1 + k * 1.7;
                    g += d[k] * cos(dot(d[k], x) * f + t * (1.6 + k * 0.5 + flow * 4)) * (0.035 / (1 + k * 0.4));
                }
                return float3(g.x, 0, g.y);
            }

            half4 frag(V i) : SV_Target
            {
                float depth = i.c.r * 4, flow = i.c.g;
                float3 n = normalize(i.n + Ripple(i.w.xz, _Time.y, flow));
                float3 view = normalize(GetCameraPositionWS() - i.w);
                Light sun = GetMainLight(TransformWorldToShadowCoord(i.w));
                float3 water = lerp(float3(0.10, 0.42, 0.40), float3(0.008, 0.07, 0.13), saturate(depth / 3));
                float3 lit = water * (0.35 + 0.75 * saturate(dot(n, sun.direction)) * sun.shadowAttenuation);
                float fresnel = 0.02 + 0.98 * pow(1 - saturate(dot(n, view)), 5);
                float3 r = reflect(-view, n);
                float3 sky = lerp(float3(0.62, 0.72, 0.82), float3(0.20, 0.38, 0.68), saturate(r.y * 1.6));
                float3 color = lerp(lit, sky, saturate(fresnel * 1.6));
                float spec = pow(saturate(dot(r, sun.direction)), 220) * 3;
                color += sun.color * spec * sun.shadowAttenuation;
                float foam = saturate(1 - depth / 0.25) * 0.6 + saturate((i.c.b - 0.85) * 4) * 0.12;
                color = lerp(color, float3(0.85, 0.9, 0.92) * (0.5 + 0.5 * sun.shadowAttenuation), saturate(foam));
                float alpha = max(lerp(0.35, 0.93, saturate(depth / 2.2)), saturate(foam));
                return half4(color, saturate(max(alpha, fresnel) + spec));
            }
            ENDHLSL
        }
    }
}
