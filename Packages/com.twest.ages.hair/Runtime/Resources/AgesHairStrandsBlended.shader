// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// AGES/Hair/Strands Blended: the AGES strand ribbons (same buffers, deformation and shading model as AGES/Hair/Strands), blended by coverage
// instead of dithered. AGES/Hair/Strands keeps a strand thinner than a pixel at one pixel wide and drops a share of its pixels by screen noise;
// with no temporal resolve that share stays a fixed dot pattern. Here the same coverage is the strand's alpha, scaled by _Density (a groom that
// carries a fraction of the real strand count stands for several strands per drawn one) and faded across the ribbon width.
// Drawn in the transparent queue with no depth write. Shadows are cast as before.
// Lighting: the R/TT/TRT lobes use the strand tangent as AGES does; the diffuse, the ambient and the shadow lookup use the hair's volume normal
// (out from _HairCentre, set each frame by the owner) blended with the view normal.
// Depth: lit only that way, every strand of a head of hair is lit alike, so the hair reads as one smooth painted shell. With a scalp distance map
// (_HairScalpMap, baked by AgesHairScalpMap; _HairScalpFrame takes the groom's rest space into it) each point knows its height above the scalp and
// the hair darkens toward the roots and under the outer layer (_HairDepthShade over _HairDepthRange), as hair shadows the hair under it. Strands
// rooted within the same _HairLockSize cell share a brightness offset (_HairLockVariation), so the hair breaks into locks rather than one even colour.
Shader "AGES/Hair/Strands Blended"
{
    Properties
    {
        _BaseColor ("Colour", Color) = (0.25, 0.14, 0.07, 1)
        _Roughness ("Roughness", Range(0, 1)) = 0.35
        _Specular ("Specular", Range(0, 1)) = 0.5
        _Scatter ("Scatter", Range(0, 1)) = 1
        _Backlit ("Backlit", Range(0, 1)) = 1
        _Density ("Strands per drawn strand", Range(1, 12)) = 4
        _Volume ("Volume normal share", Range(0, 1)) = 0.75
        _ShadowLift ("Shadow lookup outside the hair (m)", Range(0, 0.05)) = 0.02
        [HideInInspector] _HairCentre ("Head centre (world, w = 1 when set)", Vector) = (0, 0, 0, 0)
        _HairScalpMap ("Scalp distance map (AgesHairScalpMap; black = no depth)", 2D) = "black" {}
        _HairDepthShade ("Darkening at the scalp", Range(0, 1)) = 0.6
        _HairDepthRange ("Height over which the darkening lifts (m)", Range(0.001, 0.05)) = 0.012
        _HairLockVariation ("Brightness variation between locks", Range(0, 0.5)) = 0.2
        _HairLockSize ("Lock size at the root (m)", Range(0.002, 0.05)) = 0.01
        _HairBackFade ("Fade strands on the far side of the hair volume", Range(0, 1)) = 0
        [HideInInspector] _HairDebugUnderside ("Debug: far-side strands drawn magenta", Float) = 0
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Transparent" "Queue" = "Transparent" "IgnoreProjector" = "True" }
        HLSLINCLUDE
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.twest.ages.hair/ShaderLibrary/ages_hair_layout.hlsl"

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

            #include "Packages/com.twest.ages.hair/Shaders/EpicDerived/ages_hair_interpolate.hlsl"
            #include "Packages/com.twest.ages.hair/Shaders/EpicDerived/ages_hair_bsdf.hlsl"

            CBUFFER_START(UnityPerMaterial)
            float4 _BaseColor;
            float _Roughness, _Specular, _Scatter, _Backlit, _Density, _Volume, _ShadowLift;
            float4 _HairCentre;
            float _HairDepthShade, _HairDepthRange, _HairLockVariation, _HairLockSize, _HairBackFade, _HairDebugUnderside;
            float4x4 _HairScalpFrame;
            CBUFFER_END
            TEXTURE2D(_HairScalpMap); SAMPLER(sampler_HairScalpMap);

            // 0 at the scalp .. 1 at _HairDepthRange above it (and wherever there is no map); the darkening's lift
            float AgesHairDepthLift(float3 restPosition)
            {
                float3 q = mul(_HairScalpFrame, float4(restPosition, 1)).xyz;
                float r = length(q);
                if (r < 1e-5) return 1;
                float2 uv = float2(atan2(q.x, q.z) / (2 * PI) + 0.5, acos(clamp(q.y / r, -1, 1)) / PI);
                float scalp = SAMPLE_TEXTURE2D_LOD(_HairScalpMap, sampler_HairScalpMap, uv, 0).r;
                return scalp > 0 ? saturate((r - scalp) / max(_HairDepthRange, 1e-4)) : 1;
            }

            // a brightness offset shared by the strands rooted together: those whose roots (at rest) fall in the same _HairLockSize cell, so the
            // hair breaks into locks a few millimetres to a centimetre across rather than one even colour (unbound grooms: the root triangle)
            float AgesHairLockShade(uint curve)
            {
                AgesHairRoot root = _HairRoots[curve];
                uint key = root.tri;
                if (_HairBound != 0)
                {
                    AgesHairTriangle t = _HairTriangles[root.tri];
                    float3 rest = _HairRestVertices[t.v0] * (1 - root.b1 - root.b2) + _HairRestVertices[t.v1] * root.b1 + _HairRestVertices[t.v2] * root.b2;
                    int3 cell = (int3)floor(rest / max(_HairLockSize, 1e-4));
                    key = (uint)cell.x * 73856093u ^ (uint)cell.y * 19349663u ^ (uint)cell.z * 83492791u;
                }
                key = key * 747796405u + 2891336453u; key = ((key >> ((key >> 28u) + 4u)) ^ key) * 277803737u; key = (key >> 22u) ^ key;
                return 1 + _HairLockVariation * ((key & 0xFFFFu) / 65535.0 * 2 - 1);
            }
        ENDHLSL

        Pass
        {
            Name "Forward"
            Tags { "LightMode" = "UniversalForward" }
            Cull Off
            ZWrite Off
            Blend SrcAlpha OneMinusSrcAlpha

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fog

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 towardRoot : TEXCOORD1;
                float coverage : TEXCOORD2;
                float across : TEXCOORD3;          // -1 .. 1 across the ribbon
                float pixels : TEXCOORD4;          // ribbon width in pixels
                float fog : TEXCOORD5;
                float shade : TEXCOORD6;           // depth darkening times the lock's brightness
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
                // Never thinner than about a pixel and a half (so the soft edge has room); coverage keeps the apparent width.
                float w = abs(TransformWorldToHClip(position).w);
                float pixel = w / max(abs(UNITY_MATRIX_P[1][1]) * _ScreenParams.y, 1e-6);
                float drawn = max(radius, pixel * 0.75);

                Varyings o;
                o.positionWS = position + side * drawn * (corner.y == 0 ? -1.0 : 1.0);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.towardRoot = -tangent;
                o.coverage = saturate(radius / max(drawn, 1e-9));
                o.across = corner.y == 0 ? -1.0 : 1.0;
                o.pixels = 2.0 * drawn / max(pixel, 1e-9);
                o.fog = ComputeFogFactor(o.positionCS.z);
                float lift = AgesHairDepthLift(_HairPoints[segment.x + corner.x].pos);
                o.shade = lerp(1 - _HairDepthShade, 1, lift) * AgesHairLockShade(segment.y);
                return o;
            }

            float4 Frag(Varyings i) : SV_Target
            {
                // a strand wider than a pixel fades over its outer pixel; a thinner one is already spread over 1.5 px by the vertex shader
                float edge = saturate((1.0 - abs(i.across)) * 0.5 * max(i.pixels, 1.0) + 0.25);
                float alpha = saturate(i.coverage * _Density) * edge;
                clip(alpha - 1.0 / 255.0);

                AgesHairSurface s;
                s.baseColor = _BaseColor.rgb * i.shade;
                s.roughness = _Roughness;
                s.specular = _Specular;
                s.scatter = _Scatter;
                s.backlit = _Backlit;
                s.area = 0;

                float3 N = normalize(i.towardRoot);
                float3 V = GetWorldSpaceNormalizeViewDir(i.positionWS);
                float3 fake = normalize(V - N * dot(V, N));
                // the volume normal: out from the head centre, square to the strand
                float3 out_ = _HairCentre.w > 0.5 ? i.positionWS - _HairCentre.xyz : fake;
                out_ = out_ - N * dot(out_, N);
                float3 Nv = dot(out_, out_) > 1e-8 ? normalize(out_) : fake;
                float3 Nd = normalize(lerp(fake, Nv, _Volume * (_HairCentre.w > 0.5 ? 1.0 : 0.0)) + 1e-5);
                // the far side of the hair volume (its outward normal turned from the camera): the inside and underside of the hair, seen through
                // the near layer. _HairBackFade fades it out (front-facing hair only); the debug switch shows it magenta
                float facing = _HairCentre.w > 0.5 ? dot(Nv, V) : 1;
                alpha *= lerp(1, saturate(facing * 4 + 1), _HairBackFade);
                if (_HairDebugUnderside > 0.5 && facing < 0) return float4(1, 0, 1, alpha);

                Light light = GetMainLight(TransformWorldToShadowCoord(i.positionWS + Nv * _ShadowLift));
                float shadow = light.shadowAttenuation;
                float3 L = light.direction;
                // the lobes (shine and the coloured glints) on the strand tangent
                float3 colour = AgesHairShading(s, L, V, N, shadow, false) * light.color * shadow * PI;
                // the multiple scattering of the AGES diffuse, round the volume normal: wrapped, so the light rolls over the head of hair
                float kajiya = 1 - abs(dot(N, L));
                float wrapped = saturate((dot(Nd, L) + 0.6) / 1.6);
                float amount = (1 / PI) * lerp(wrapped, kajiya * wrapped, 0.33) * s.scatter;
                float luma = dot(s.baseColor, float3(0.3, 0.59, 0.11));
                float3 tint = shadow < 1 ? pow(abs(s.baseColor / max(luma, 0.0001)), 1 - shadow) : 1;
                colour += sqrt(abs(s.baseColor)) * amount * tint * light.color * lerp(0.35, 1.0, shadow) * PI;
                // sky light from the volume normal
                colour += SampleSH(Nd) * s.baseColor;
                colour = MixFog(colour, i.fog);
                return float4(colour, alpha);
            }
            ENDHLSL
        }

        // Ribbons turned toward the light: strands cast on each other and on the scene (as AGES/Hair/Strands).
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
