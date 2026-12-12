// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: adds the indirect light to the deferred scene color. Pass 0 is
// diffuse (irradiance * diffuse color / pi), pass 1 the traced reflections with
// URP's environment BRDF. Material values are read as URP's GBuffer packs them.
Shader "Hidden/AGES/GI/Composite"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        ZWrite Off ZTest Always Cull Off
        Blend One One

        HLSLINCLUDE
        #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
        #include "Packages/com.unity.render-pipelines.core/Runtime/Utilities/Blit.hlsl"

        Texture2D<float4> _AgesGiIrradiance;
        Texture2D<float4> _AgesGiReflections;
        Texture2D<float4> _AgesGiAlbedo;    // GBuffer0: albedo, material flags
        Texture2D<float4> _AgesGiSpecular;  // GBuffer1: specular color or reflectivity, occlusion
        Texture2D<float4> _AgesGiNormals;   // GBuffer2: world normal, smoothness
        float4x4 _AgesGiViewProjInv;        // to camera-relative world
        float4 _AgesGiPlatform;
        float4 _AgesGiScreenSize;
        float _AgesGiIntensity;

        bool SpecularSetup(float4 gbuffer0) { return ((uint)round(gbuffer0.a * 255.0) & 8u) != 0; }

        float Reflectivity(float4 gbuffer0, float4 gbuffer1)
        {
            return SpecularSetup(gbuffer0) ? max(gbuffer1.r, max(gbuffer1.g, gbuffer1.b)) : gbuffer1.r;
        }
        ENDHLSL

        Pass
        {
            Name "Diffuse"
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag

            float4 Frag(Varyings input) : SV_Target
            {
                int3 pixel = int3(input.positionCS.xy, 0);
                float4 irradiance = _AgesGiIrradiance.Load(pixel);
                if (irradiance.a <= 0) return 0;
                float4 g0 = _AgesGiAlbedo.Load(pixel);
                float4 g1 = _AgesGiSpecular.Load(pixel);
                float3 diffuse = g0.rgb * (1 - Reflectivity(g0, g1));
                return float4(irradiance.rgb * diffuse * (g1.a * _AgesGiIntensity / PI), 0);
            }
            ENDHLSL
        }

        Pass
        {
            Name "Specular"
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag

            float4 Frag(Varyings input) : SV_Target
            {
                int3 pixel = int3(input.positionCS.xy, 0);
                float4 reflection = _AgesGiReflections.Load(pixel);
                if (reflection.a <= 0) return 0;
                float4 g0 = _AgesGiAlbedo.Load(pixel);
                float4 g1 = _AgesGiSpecular.Load(pixel);
                float4 g2 = _AgesGiNormals.Load(pixel);

                float reflectivity = Reflectivity(g0, g1);
                float metallic = saturate((reflectivity - 0.04) / 0.96);
                float3 specular = SpecularSetup(g0) ? g1.rgb : lerp(0.04, g0.rgb, metallic);

                float2 ndc = input.positionCS.xy * _AgesGiScreenSize.zw * 2 - 1;
                ndc.y *= _AgesGiPlatform.x;
                float4 p = mul(_AgesGiViewProjInv, float4(ndc, 0.5, 1));
                float3 v = -normalize(p.xyz / p.w);
                float nv = saturate(dot(normalize(g2.xyz), v));

                float roughness = (1 - g2.a) * (1 - g2.a);
                float grazing = saturate(g2.a + reflectivity);
                float fresnel = Pow4(1 - nv);
                float3 brdf = lerp(specular, grazing, fresnel) / (roughness * roughness + 1);
                return float4(reflection.rgb * brdf * (g1.a * _AgesGiIntensity), 0);
            }
            ENDHLSL
        }
    }
}
