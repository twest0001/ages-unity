// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The water surface: instanced tiles chosen by ages_water, displaced by the shared
// wave buffers, shaded with the single-layer water volume model. One pass. It reads
// the camera colour and depth that URP made before transparents.
Shader "Hidden/AGES/Water/Surface"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Transparent-100" "RenderType" = "Opaque" }
        Pass
        {
            Name "AgesWater"
            Tags { "LightMode" = "AgesWater" }
            Cull Off
            ZWrite On
            ZTest LEqual
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _SHADOWS_SOFT _SHADOWS_SOFT_LOW _SHADOWS_SOFT_MEDIUM _SHADOWS_SOFT_HIGH
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fog
            #pragma multi_compile _ AGES_WATER_SKY
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareOpaqueTexture.hlsl"
            #include "../EpicDerived/AgesWaterGerstner.hlsl"
            #include "../EpicDerived/AgesWaterVolume.hlsl"

            #define AGES_RIVER 0

            struct Tile
            {
                float3 center;
                float heightMorph;
                float sizeForward;
                float sizeRight;
                uint lod;
                uint density;
                uint bodyIndex;
                uint flags;
            };
            StructuredBuffer<Tile> _AgesWaterTiles;

            TEXTURE2D(_AgesWaterInfo);   // r surface height, g depth, b flow forward, a flow right
            float4 _AgesWaterInfoRect;   // origin right, origin forward, 1 / width, 1 / height (metres)
            float _AgesWaterCells;       // grid cells per tile side of the mesh being drawn
            float _AgesWaterTime;
            float _AgesWaterTileOffset;

            float4 _AgesWaterScattering;    // rgb 1/m
            float4 _AgesWaterAbsorption;    // rgb 1/m
            float4 _AgesWaterBehindScale;   // rgb
            float4 _AgesWaterFoamColor;
            float4 _AgesWaterParams0;       // phaseG, refraction strength, roughness, ripple strength
            float4 _AgesWaterParams1;       // foam depth, foam wave threshold, ripple scale, ripple speed
            float4 _AgesWaterParams2;       // ior, reserved...

            struct A { float3 local : POSITION; uint id : SV_InstanceID; };
            struct V
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 normalWS : TEXCOORD1;
                float4 info : TEXCOORD2; // wave height above plane, depth, flow forward, flow right
                float attenuation : TEXCOORD3;
            };

            float4 SampleInfo(float2 rightForward)
            {
                float2 uv = (rightForward - _AgesWaterInfoRect.xy) * _AgesWaterInfoRect.zw;
                return SAMPLE_TEXTURE2D_LOD(_AgesWaterInfo, sampler_LinearClamp, uv, 0);
            }

            V vert(A i)
            {
                Tile tile = _AgesWaterTiles[(uint)_AgesWaterTileOffset + i.id];
                AgesWaterBodyGpu body = _AgesWaterBodies[tile.bodyIndex];

                // Grid position g in cells. Odd vertices move to the even one below
                // as the tile morphs towards the coarser grid, and always on the
                // tile's edge, where the neighbour may be a level coarser.
                float2 g = i.local.xz * _AgesWaterCells;
                float2 odd = fmod(g, 2.0);
                float2 edge = float2(g.x < 0.5 || g.x > _AgesWaterCells - 0.5, g.y < 0.5 || g.y > _AgesWaterCells - 0.5);
                float2 morph = ((tile.flags & 1u) ? tile.heightMorph : 0.0).xx;
                // x grid axis runs along the right axis, y along forward.
                float2 snap = float2(max(morph.x, edge.y), max(morph.y, edge.x));
                g -= odd * snap;
                float2 uv = g / _AgesWaterCells - 0.5;

                float3 pos = tile.center;
                pos.x += uv.x * tile.sizeRight;
                pos.z += uv.y * tile.sizeForward;

                float4 info = SampleInfo(pos.xz);
                float att = AgesWaterWaveAttenuation(body, info.g);
                if (body.type == AGES_RIVER || body.waveCount == 0) att = 0; // rivers carry no waves
                AgesWaveOutput w = AgesWaterGerstnerSum(body, float2(pos.z, pos.x), att);
                pos += w.offset;

                V o;
                o.positionWS = pos;
                o.positionCS = TransformWorldToHClip(pos);
                o.normalWS = w.normal;
                o.info = float4(w.offset.y, info.g, info.b, info.a);
                o.attenuation = att;
                return o;
            }

            float Hash(float2 p)
            {
                p = frac(p * float2(123.34, 456.21));
                p += dot(p, p + 45.32);
                return frac(p.x * p.y);
            }
            float ValueNoise(float2 p)
            {
                float2 i = floor(p), f = frac(p);
                f = f * f * (3 - 2 * f);
                return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x), lerp(Hash(i + float2(0, 1)), Hash(i + 1), f.x), f.y);
            }

            float3 Ripples(float2 xz, float flow, float scale, float speed, float strength)
            {
                float t = _AgesWaterTime * speed;
                float2 q = xz * scale;
                float2 g = 0;
                const float2 dirs[3] = { float2(0.8, 0.6), float2(-0.5, 0.86), float2(0.2, -0.98) };
                [unroll] for (int k = 0; k < 3; ++k)
                {
                    float f = 1 + k * 0.9;
                    float n = ValueNoise(q * f + dirs[k] * t * (1 + flow * 3));
                    float m = ValueNoise(q * f * 2.3 - dirs[k] * t * 0.7);
                    g += dirs[k] * (n + m - 1.0) * strength / (1 + k * 0.6);
                }
                return float3(g.x, 0, g.y);
            }

            half4 frag(V i, bool frontFace : SV_IsFrontFace) : SV_Target
            {
                float3 view = normalize(GetCameraPositionWS() - i.positionWS);
                float3 n = normalize(i.normalWS + Ripples(i.positionWS.xz, length(i.info.zw), _AgesWaterParams1.z, _AgesWaterParams1.w, _AgesWaterParams0.w));
                bool below = dot(view, float3(0, 1, 0)) < 0 && !frontFace;
                if (dot(n, view) < 0 && !below) n = normalize(n + view * (-dot(n, view) + 0.01));

                float2 screenUV = i.positionCS.xy / _ScaledScreenParams.xy;
                float surfaceEye = LinearEyeDepth(i.positionWS, GetWorldToViewMatrix());
                Light sun = GetMainLight(TransformWorldToShadowCoord(i.positionWS));
                float3 sunLight = sun.color;
                float3 ambient = SampleSH(float3(0, 1, 0));
                float f0 = 0.02;
                float cosV = saturate(dot(n, view));
                float fresnel = f0 + (1 - f0) * pow(1 - cosV, 5);

                float3 reflection = GlossyEnvironmentReflection(reflect(-view, n), i.positionWS, _AgesWaterParams0.z, 1.0, screenUV);
                float3 sunDir = sun.direction;
                float3 r = reflect(-view, n);
                float spec = pow(saturate(dot(r, sunDir)), lerp(900, 60, _AgesWaterParams0.z)) * (3.0 / max(_AgesWaterParams0.z, 0.05)) * 0.1;
                reflection += sunLight * spec * sun.shadowAttenuation;

                if (below)
                {
                    // Seen from underneath: the medium itself, lit from above, plus the sky through the surface.
                    float3 ext = _AgesWaterScattering.rgb + _AgesWaterAbsorption.rgb;
                    float3 inscatter = ambient * AgesWaterIsotropicPhase() * _AgesWaterScattering.rgb / max(ext, 1e-4) * 3.0;
                    // Snell's window: looking up steeply shows the sky, the rest the medium.
                    float3 sky = SampleSH(float3(0, 1, 0)) + sunLight * 0.5 * sun.shadowAttenuation;
                    float window = saturate((dot(view, float3(0, -1, 0)) - 0.66) * 6.0);
                    return half4(lerp(inscatter, sky * exp(-ext * 2.0), window), 1);
                }

                float2 sceneUV = screenUV;
                float sceneEye = LinearEyeDepth(SampleSceneDepth(sceneUV), _ZBufferParams);
                float volume = max(sceneEye - surfaceEye, 0);

                // Refraction, weakened with the thickness of the water (UE: 30 cm).
                float ior = _AgesWaterParams2.x;
                float3 refracted = refract(-view, n, 1.0 / ior);
                // The bend is a view-space angle: scale it to the screen at the surface's distance.
                float3 bendView = mul((float3x3)UNITY_MATRIX_V, refracted + view);
                float2 bend = bendView.xy / max(surfaceEye, 0.1) * _AgesWaterParams0.y * saturate(volume / 0.3);
                float2 bentUV = clamp(screenUV + bend * float2(0.5, -0.5) * float2(UNITY_MATRIX_P._m00, UNITY_MATRIX_P._m11), 0.001, 0.999);
                float bentEye = LinearEyeDepth(SampleSceneDepth(bentUV), _ZBufferParams);
                if (bentEye > surfaceEye) { sceneUV = bentUV; sceneEye = bentEye; volume = max(bentEye - surfaceEye, 0); }
                float3 behind = SampleSceneColor(sceneUV);

                // Depth of the scene point below the water top, for the light that reaches it.
                float3 rayDir = normalize(i.positionWS - GetCameraPositionWS());
                float3 scenePos = GetCameraPositionWS() + rayDir * (sceneEye / max(dot(rayDir, -UNITY_MATRIX_V[2].xyz), 1e-3));
                float toTop = max(i.positionWS.y - scenePos.y, 0);

                AgesWaterMedium m;
                m.scattering = _AgesWaterScattering.rgb;
                m.absorption = _AgesWaterAbsorption.rgb;
                m.phaseG = _AgesWaterParams0.x;
                m.colorScaleBehind = lerp(1.0, _AgesWaterBehindScale.rgb, saturate(volume * 0.02));
                float3 sunIlluminance = sunLight * 3.14159;
                float3 ambientIlluminance = ambient * 3.14159;
                float cosPhase = dot(sunDir, refracted);
                AgesWaterVolumeResult vol = AgesWaterEvaluateVolume(m, volume, behind, toTop, sunIlluminance, ambientIlluminance,
                    sun.shadowAttenuation * sun.distanceAttenuation, cosPhase, fresnel.xxx);

                float3 color = vol.luminance + reflection * fresnel;

                // Foam at the shore and on steep crests.
                float shore = 1 - saturate(volume / max(_AgesWaterParams1.x, 0.01));
                float crest = saturate((i.info.x - _AgesWaterParams1.y) * 4) * i.attenuation;
                float foamNoise = ValueNoise(i.positionWS.xz * 3.1 + _AgesWaterTime * 0.2) * 0.6 + ValueNoise(i.positionWS.xz * 9.7 - _AgesWaterTime * 0.35) * 0.4;
                float foam = saturate((shore * 1.2 + crest) * smoothstep(0.25, 0.75, foamNoise + shore * 0.3));
                float3 foamLit = _AgesWaterFoamColor.rgb * (ambient + sunLight * saturate(dot(n, sunDir)) * sun.shadowAttenuation);
                color = lerp(color, foamLit, foam * _AgesWaterFoamColor.a);

                color = MixFog(color, ComputeFogFactor(i.positionCS.z));
                return half4(color, 1);
            }
            ENDHLSL
        }
    }
}
