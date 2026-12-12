// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Draws strands as camera-facing ribbons pulled from buffers (6 vertices per
// segment). The deformation and the shading model are in EpicDerived/.
Shader "AGES/Hair/Strands"
{
    Properties
    {
        _BaseColor ("Colour", Color) = (0.25, 0.14, 0.07, 1)
        _Roughness ("Roughness", Range(0, 1)) = 0.35
        _Specular ("Specular", Range(0, 1)) = 0.5
        _Scatter ("Scatter", Range(0, 1)) = 1
        _Backlit ("Backlit", Range(0, 1)) = 1
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Opaque" "Queue" = "AlphaTest" }
        HLSLINCLUDE
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Random.hlsl"
            #include "../ShaderLibrary/ages_hair_layout.hlsl"

            StructuredBuffer<AgesHairPoint> _HairPoints;
            StructuredBuffer<AgesHairInterp> _HairInterp;
            StructuredBuffer<AgesHairGuideDelta> _HairDeltas;
            StructuredBuffer<AgesHairRoot> _HairRoots;
            StructuredBuffer<AgesHairTriangle> _HairTriangles;
            StructuredBuffer<float3> _HairRestVertices;
            StructuredBuffer<float3> _HairVertices;
            StructuredBuffer<uint2> _HairSegments; // first point, curve
            float4x4 _HairLocalToWorld;
            float _HairRadius;                     // world units at radius 1
            uint _HairPointsPerGuide;
            uint _HairBound;

            #include "EpicDerived/ages_hair_interpolate.hlsl"
            #include "EpicDerived/ages_hair_bsdf.hlsl"

            CBUFFER_START(UnityPerMaterial)
            float4 _BaseColor;
            float _Roughness, _Specular, _Scatter, _Backlit;
            CBUFFER_END

        ENDHLSL

        Pass
        {
            Name "Forward"
            Tags { "LightMode" = "UniversalForward" }
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 towardRoot : TEXCOORD1;
                float coverage : TEXCOORD2;
            };

            Varyings Vert(uint id : SV_VertexID)
            {
                // Two triangles: (end, side) per corner.
                const uint2 corners[6] = { uint2(0, 0), uint2(1, 0), uint2(0, 1), uint2(0, 1), uint2(1, 0), uint2(1, 1) };
                uint2 corner = corners[id % 6];
                uint2 segment = _HairSegments[id / 6];
                float3 a = mul(_HairLocalToWorld, float4(AgesHairStrandPoint(segment.y, segment.x), 1)).xyz;
                float3 b = mul(_HairLocalToWorld, float4(AgesHairStrandPoint(segment.y, segment.x + 1), 1)).xyz;
                float3 tangent = normalize(b - a);
                float3 position = corner.x == 0 ? a : b;
                float3 view = GetWorldSpaceNormalizeViewDir(position);
                float3 side = normalize(cross(tangent, view));

                float radius = AgesHairRadius01(_HairPoints[segment.x + corner.x].radiusU) * _HairRadius;
                // Never thinner than a pixel; coverage keeps the apparent width.
                float w = abs(TransformWorldToHClip(position).w);
                float pixel = w / max(abs(UNITY_MATRIX_P[1][1]) * _ScreenParams.y, 1e-6);
                float drawn = max(radius, pixel);

                Varyings o;
                o.positionWS = position + side * drawn * (corner.y == 0 ? -1.0 : 1.0);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.towardRoot = -tangent;
                o.coverage = saturate(radius / max(drawn, 1e-9));
                return o;
            }

            float4 Frag(Varyings i) : SV_Target
            {
                clip(i.coverage - InterleavedGradientNoise(i.positionCS.xy, 0));

                AgesHairSurface s;
                s.baseColor = _BaseColor.rgb;
                s.roughness = _Roughness;
                s.specular = _Specular;
                s.scatter = _Scatter;
                s.backlit = _Backlit;
                s.area = 0;

                float3 N = normalize(i.towardRoot);
                float3 V = GetWorldSpaceNormalizeViewDir(i.positionWS);
                Light light = GetMainLight(TransformWorldToShadowCoord(i.positionWS));
                float shadow = light.shadowAttenuation;
                float3 colour = AgesHairShading(s, light.direction, V, N, shadow, true) * light.color * shadow * PI;
                float3 fake = normalize(V - N * dot(V, N));
                colour += SampleSH(fake) * s.baseColor;
                return float4(colour, 1);
            }
            ENDHLSL
        }

        // Ribbons turned toward the light: strands cast on each other and on the scene.
        Pass
        {
            Name "ShadowCaster"
            Tags { "LightMode" = "ShadowCaster" }
            Cull Off
            ColorMask 0

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex ShadowVert
            #pragma fragment ShadowFrag

            float3 _LightDirection;

            float4 ShadowVert(uint id : SV_VertexID) : SV_POSITION
            {
                const uint2 corners[6] = { uint2(0, 0), uint2(1, 0), uint2(0, 1), uint2(0, 1), uint2(1, 0), uint2(1, 1) };
                uint2 corner = corners[id % 6];
                uint2 segment = _HairSegments[id / 6];
                float3 a = mul(_HairLocalToWorld, float4(AgesHairStrandPoint(segment.y, segment.x), 1)).xyz;
                float3 b = mul(_HairLocalToWorld, float4(AgesHairStrandPoint(segment.y, segment.x + 1), 1)).xyz;
                float3 side = normalize(cross(b - a, _LightDirection));
                float radius = AgesHairRadius01(_HairPoints[segment.x + corner.x].radiusU) * _HairRadius;
                float3 position = (corner.x == 0 ? a : b) + side * radius * (corner.y == 0 ? -1.0 : 1.0);
                position = ApplyShadowBias(position, _LightDirection, _LightDirection);
                return ApplyShadowClamping(TransformWorldToHClip(position));
            }

            half4 ShadowFrag() : SV_Target { return 0; }
            ENDHLSL
        }
    }
}
