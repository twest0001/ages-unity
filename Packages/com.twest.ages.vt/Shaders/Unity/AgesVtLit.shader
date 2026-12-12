// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A surface that reads the scene's primary virtual texture. Outside its box, or
// before its coarsest pages exist, it shows its own colour.
Shader "AGES/Virtual Texture/Lit"
{
    Properties
    {
        _BaseColor ("Colour outside the virtual texture", Color) = (0.5, 0.5, 0.5, 1)
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Opaque" "Queue" = "Geometry" }

        HLSLINCLUDE
        #pragma target 4.5
        #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
        // InterleavedGradientNoise
        #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Random.hlsl"
        #include "Packages/com.twest.ages.vt/ShaderLibrary/ages_vt_bindings.hlsl"

        CBUFFER_START(UnityPerMaterial)
            float4 _BaseColor;
        CBUFFER_END

        struct Attributes
        {
            float4 positionOS : POSITION;
            float3 normalOS : NORMAL;
        };

        struct Varyings
        {
            float4 positionCS : SV_POSITION;
            float3 positionWS : TEXCOORD0;
            float3 normalWS : TEXCOORD1;
        };

        Varyings Vert(Attributes input)
        {
            Varyings o;
            o.positionWS = TransformObjectToWorld(input.positionOS.xyz);
            o.positionCS = TransformWorldToHClip(o.positionWS);
            o.normalWS = TransformObjectToWorldNormal(input.normalOS);
            return o;
        }
        ENDHLSL

        Pass
        {
            Name "ForwardLit"
            Tags { "LightMode" = "UniversalForward" }

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.twest.ages.vt/Shaders/EpicDerived/AgesVtSample.hlsl"
            #include "Packages/com.twest.ages.vt/Shaders/EpicDerived/AgesVtWritePack.hlsl"

            float4 Frag(Varyings input) : SV_Target
            {
                float3 albedo = _BaseColor.rgb;
                float3 normal = normalize(input.normalWS);
                if (_AgesVtValid != 0)
                {
                    AgesVtGpuTexture t = _AgesVtConstants[_AgesVtTextureIndex];
                    float3 p = input.positionWS - _AgesVtRenderOrigin;
                    float noise = InterleavedGradientNoise(input.positionCS.xy, 0);
                    AgesVtSampleInfo info = AgesVtSample(t, p, ddx(p), ddy(p), noise);
                    if (info.valid)
                    {
                        float4 s0 = SAMPLE_TEXTURE2D_GRAD(_AgesVtAtlas0, sampler_linear_clamp_aniso8, info.uv, info.dx, info.dy);
                        float4 s1 = SAMPLE_TEXTURE2D_GRAD(_AgesVtAtlas1, sampler_linear_clamp_aniso8, info.uv, info.dx, info.dy);
                        AgesVtSurface surface = AgesVtUnpack(_AgesVtContents, s0, s1, t.height_unpack.xy);
                        albedo = surface.baseColor;
                        if (_AgesVtShowLevels != 0)
                        {
                            // Hues around the colour wheel, one per level.
                            float hue = frac(info.level * 0.17);
                            float3 tint = saturate(abs(frac(hue + float3(0, 2.0 / 3.0, 1.0 / 3.0)) * 6 - 3) - 1);
                            albedo = lerp(albedo, tint, 0.6);
                        }
                        if (_AgesVtContents == AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS)
                        {
                            // The stored normal is in the volume's axes.
                            float3 u = normalize(t.axis_u_over_size.xyz);
                            float3 v = normalize(t.axis_v_over_size.xyz);
                            float3 up = normalize(t.axis_up_over_size.xyz);
                            normal = normalize(surface.normal.x * u + surface.normal.y * v + surface.normal.z * up);
                        }
                    }
                }
                Light light = GetMainLight(TransformWorldToShadowCoord(input.positionWS));
                float3 lighting = light.color * (saturate(dot(normal, light.direction)) * light.shadowAttenuation)
                                + SampleSH(normal);
                return float4(albedo * lighting, 1);
            }
            ENDHLSL
        }

        Pass
        {
            Name "AgesVtFeedback"
            Tags { "LightMode" = "AgesVtFeedback" }

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.twest.ages.vt/Shaders/EpicDerived/AgesVtFeedback.hlsl"

            // The target holds the complement of the word; 0 (cleared) is "empty".
            uint Frag(Varyings input) : SV_Target
            {
                if (_AgesVtValid == 0) return 0u;
                AgesVtGpuTexture t = _AgesVtConstants[_AgesVtTextureIndex];
                float3 p = input.positionWS - _AgesVtRenderOrigin;
                float noise = InterleavedGradientNoise(input.positionCS.xy, 0);
                return ~AgesVtFeedbackWord(t, p, ddx(p), ddy(p), _AgesVtFeedbackMipBias, noise);
            }
            ENDHLSL
        }

        Pass
        {
            Name "ShadowCaster"
            Tags { "LightMode" = "ShadowCaster" }
            ColorMask 0

            HLSLPROGRAM
            #pragma vertex VertShadow
            #pragma fragment FragShadow
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"

            float3 _LightDirection;

            float4 VertShadow(Attributes input) : SV_POSITION
            {
                float3 p = TransformObjectToWorld(input.positionOS.xyz);
                float3 n = TransformObjectToWorldNormal(input.normalOS);
                return ApplyShadowClamping(TransformWorldToHClip(ApplyShadowBias(p, n, _LightDirection)));
            }

            float4 FragShadow() : SV_Target { return 0; }
            ENDHLSL
        }

        Pass
        {
            Name "DepthOnly"
            Tags { "LightMode" = "DepthOnly" }
            ColorMask R

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            float Frag(Varyings input) : SV_Target { return input.positionCS.z; }
            ENDHLSL
        }
    }
}
