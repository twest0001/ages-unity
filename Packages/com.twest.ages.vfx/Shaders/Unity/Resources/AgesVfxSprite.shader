// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Unlit particle quads read from the AGES particle buffer: six vertices per instance. Drawn after the
// AGES sky fog composite, so they apply the fog themselves (AgesSkyFog.hlsl), by blend mode.
Shader "AGES/VFX/Sprite"
{
    Properties
    {
        [MainTexture] _BaseMap ("Texture", 2D) = "white" {}
        [MainColor] [HDR] _BaseColor ("Color", Color) = (1, 1, 1, 1)
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlend ("Source blend", Float) = 5
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Destination blend", Float) = 10
        [Toggle] _SoftCircle ("Soft circle", Float) = 1
    }
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Transparent" "RenderType" = "Transparent" }
        Pass
        {
            Tags { "LightMode" = "UniversalForward" }
            Blend [_SrcBlend] [_DstBlend]
            ZWrite Off
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.twest.ages.vfx/ShaderLibrary/ages_vfx_records.hlsl"
            #include "Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl"

            StructuredBuffer<AgesVfxParticle> _AgesVfxParticles;
            uint _AgesVfxFirst;
            uint _AgesVfxFacing;
            float4 _AgesVfxFacingAxis;
            float _AgesVfxStretch;
            float4 _AgesVfxSubImages;

            TEXTURE2D(_BaseMap);
            SAMPLER(sampler_BaseMap);
            float4 _BaseColor;
            float _SoftCircle;
            float _SrcBlend;
            float _DstBlend;

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
                float2 local : TEXCOORD1;
                float3 positionWS : TEXCOORD2;
            };

            Varyings Vert(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
            {
                static const float2 corners[6] =
                {
                    float2(-0.5, -0.5), float2(-0.5, 0.5), float2(0.5, 0.5),
                    float2(-0.5, -0.5), float2(0.5, 0.5), float2(0.5, -0.5)
                };
                AgesVfxParticle p = _AgesVfxParticles[_AgesVfxFirst + instance];
                float2 corner = corners[vertex % 6];
                float3 toCamera = _WorldSpaceCameraPos - p.position;
                float3 right = UNITY_MATRIX_V[0].xyz;
                float3 up = UNITY_MATRIX_V[1].xyz;
                float2 size = p.size;
                float2 offset = corner;
                if (_AgesVfxFacing == 0u)
                {
                    float s, c;
                    sincos(p.rotation, s, c);
                    offset = float2(c * corner.x * size.x - s * corner.y * size.y,
                                    s * corner.x * size.x + c * corner.y * size.y);
                }
                else
                {
                    float speed = length(p.velocity);
                    if (_AgesVfxFacing == 1u)
                    {
                        if (speed > 1e-4) up = p.velocity / speed;
                        size.y += speed * _AgesVfxStretch;
                    }
                    else
                    {
                        up = _AgesVfxFacingAxis.xyz;
                    }
                    float3 side = cross(up, toCamera);
                    float len = length(side);
                    if (len > 1e-4) right = side / len;
                    offset = corner * size;
                }

                Varyings o;
                o.positionWS = p.position + right * offset.x + up * offset.y;
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.color = p.color;
                float2 grid = max(_AgesVfxSubImages.xy, 1.0);
                float frame = floor(p.sub_image);
                float row = floor(frame / grid.x);
                float2 cell = float2(frame - row * grid.x, grid.y - 1.0 - row);
                o.uv = (corner + 0.5 + cell) / grid;
                o.local = corner * 2.0;
                return o;
            }

            float4 Frag(Varyings i) : SV_Target
            {
                float4 c = SAMPLE_TEXTURE2D(_BaseMap, sampler_BaseMap, i.uv) * _BaseColor * i.color;
                if (_SoftCircle > 0.5) c.a *= saturate(1.0 - dot(i.local, i.local));
                // AGES fog in front of the particle (rgb in-scattered light, a transmittance). What is behind is
                // already fogged, so additive particles are only dimmed; premultiplied ones add the in-scatter by coverage.
                float4 fog = AgesSkyFogAt(i.positionWS);
                if (_DstBlend == 1.0) c.rgb *= fog.a;                                    // One: additive
                else if (_SrcBlend == 1.0) c.rgb = c.rgb * fog.a + fog.rgb * c.a;        // One, OneMinusSrcAlpha: premultiplied
                else c.rgb = c.rgb * fog.a + fog.rgb;                                     // SrcAlpha, OneMinusSrcAlpha
                return c;
            }
            ENDHLSL
        }
    }
}
