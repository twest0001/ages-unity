// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Demo skin: URP lit, with cheeks (vertex colour red = falloff) tinted by _Blush,
// the property the demo rig's animated map writes.
Shader "AGES/Demo/FaceSkin"
{
    Properties
    {
        _BaseColor ("Skin", Color) = (0.82, 0.58, 0.45, 1)
        _BlushColor ("Blush", Color) = (0.85, 0.16, 0.16, 1)
        _Blush ("Blush amount", Range(0, 1)) = 0
    }
    SubShader
    {
        Tags { "RenderType" = "Opaque" "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            Tags { "LightMode" = "UniversalForward" }
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHTS
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            float4 _BaseColor, _BlushColor;
            float _Blush;
            struct Attributes { float4 position : POSITION; float3 normal : NORMAL; float4 color : COLOR; };
            struct Varyings { float4 position : SV_POSITION; float3 world : TEXCOORD0; float3 normal : TEXCOORD1; float4 color : COLOR; };
            Varyings Vert(Attributes i)
            {
                Varyings o;
                o.world = TransformObjectToWorld(i.position.xyz);
                o.position = TransformWorldToHClip(o.world);
                o.normal = TransformObjectToWorldNormal(i.normal);
                o.color = i.color;
                return o;
            }
            half4 Frag(Varyings i) : SV_Target
            {
                SurfaceData s = (SurfaceData)0;
                s.albedo = lerp(_BaseColor.rgb, _BlushColor.rgb, saturate(i.color.r * _Blush));
                s.smoothness = 0.25;
                s.occlusion = 1;
                s.alpha = 1;
                InputData d = (InputData)0;
                d.positionWS = i.world;
                d.normalWS = normalize(i.normal);
                d.viewDirectionWS = GetWorldSpaceNormalizeViewDir(i.world);
                d.shadowCoord = TransformWorldToShadowCoord(i.world);
                d.bakedGI = SampleSH(d.normalWS);
                d.shadowMask = 1;
                d.normalizedScreenSpaceUV = GetNormalizedScreenSpaceUV(i.position); // Forward+ light lists
                return UniversalFragmentPBR(d, s);
            }
            ENDHLSL
        }
        UsePass "Universal Render Pipeline/Lit/ShadowCaster"
        UsePass "Universal Render Pipeline/Lit/DepthOnly"
        UsePass "Universal Render Pipeline/Lit/DepthNormals"
    }
}
