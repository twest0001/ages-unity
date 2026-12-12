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

            // One look per body, AGES_LOOK_STRIDE float4 each (AgesWaterLook.Pack):
            //  0 scattering.rgb 1/m, phase g        1 absorption.rgb 1/m, refraction strength
            //  2 colour scale behind.rgb, ior       3 foam colour, foam amount
            //  4 roughness, ripple strength, ripple scale, ripple speed
            //  5 foam depth, foam wave height, caustic strength, caustic scale
            //  6 caustic speed, caustic depth, reflection strength, reflection distance
            //  7 reflection steps, reflection thickness, flow ripple speed, flow stretch
            #define AGES_LOOK_STRIDE 8
            StructuredBuffer<float4> _AgesWaterLooks;
            float4 Look(uint body, uint slot) { return _AgesWaterLooks[body * AGES_LOOK_STRIDE + slot]; }

            struct A { float3 local : POSITION; uint id : SV_InstanceID; };
            struct V
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 normalWS : TEXCOORD1;
                float4 info : TEXCOORD2; // wave height above plane, depth, flow forward, flow right
                float attenuation : TEXCOORD3;
                nointerpolation uint body : TEXCOORD4;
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
                o.body = tile.bodyIndex;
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

            // Three octaves of noise gradients. Without current they drift on their own; with a
            // current, two layers alternate, each carried along the flow then faded out and
            // restarted, so the pattern streams downstream without stretching for ever.
            float2 RippleGradient(float2 q, float t, float flowMix)
            {
                float2 g = 0;
                const float2 dirs[3] = { float2(0.8, 0.6), float2(-0.5, 0.86), float2(0.2, -0.98) };
                [unroll] for (int k = 0; k < 3; ++k)
                {
                    float f = 1 + k * 0.9;
                    float n = ValueNoise(q * f + dirs[k] * t * (1 - flowMix));
                    float m = ValueNoise(q * f * 2.3 - dirs[k] * t * 0.7 * (1 - flowMix));
                    g += dirs[k] * (n + m - 1.0) / (1 + k * 0.6);
                }
                return g;
            }

            float3 Ripples(float2 xz, float2 flow, float scale, float speed, float strength, float flowSpeed, float stretch)
            {
                float t = _AgesWaterTime * speed;
                float v = length(flow);
                float flowMix = saturate(v * 4.0);
                float2 along = v > 1e-3 ? flow / v : float2(1, 0);
                float2 across = float2(-along.y, along.x);
                // Ripples elongate along a fast current.
                float s = lerp(1.0, stretch, saturate(v * 0.5));
                float2 p = float2(dot(xz, along) / s, dot(xz, across)) * scale;
                float2 drift = float2(v * flowSpeed / s, 0) * scale; // metres per second along the stretched axis

                const float cycle = 1.6; // seconds per layer
                float tc = _AgesWaterTime / cycle;
                float phaseA = frac(tc), phaseB = frac(tc + 0.5);
                float weightA = 1 - abs(1 - 2 * phaseA);
                float2 gA = RippleGradient(p - drift * phaseA * cycle, t, flowMix);
                float2 gB = RippleGradient(p - drift * phaseB * cycle + 17.3, t, flowMix);
                float2 g = lerp(gB, gA, weightA);
                // Back from the (along, across) frame to the world.
                float2 gw = (along * g.x / s + across * g.y) * strength;
                return float3(gw.x, 0, gw.y);
            }

            float Caustic(float2 xz, float t)
            {
                // Interference of warped waves; bright thin lines where light focuses.
                float2 p = xz * 6.28318 - 250.0, q = p;
                float c = 1.0;
                [unroll] for (int n = 0; n < 4; ++n)
                {
                    float tt = t * (1.0 - 3.5 / (n + 1.0));
                    q = p + float2(cos(tt - q.x) + sin(tt + q.y), sin(tt - q.y) + cos(tt + q.x));
                    c += 1.0 / length(float2(p.x / (sin(q.x + tt) / 0.005), p.y / (cos(q.y + tt) / 0.005)));
                }
                c /= 4.0;
                c = 1.17 - pow(max(c, 0), 1.4);
                return pow(abs(c), 8.0);
            }

            // Screen-space reflection: marches the reflected ray against the depth the scene
            // wrote before the water, refines the hit, and returns the colour there with a
            // confidence in alpha (0 where it missed, left the screen or points at the camera).
            float4 ScreenSpaceReflection(float3 positionWS, float3 dir, float2 pixel, float distance, int steps, float thickness)
            {
                float3 viewForward = -UNITY_MATRIX_V[2].xyz;
                float facing = dot(dir, viewForward);
                if (facing < 0.02) return 0;
                float step = distance / steps;
                float jitter = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
                float travelled = step * (0.2 + 0.8 * jitter);
                float prev = 0;
                float hitT = -1;
                [loop] for (int i = 0; i < steps; ++i)
                {
                    float3 pos = positionWS + dir * travelled;
                    float3 ndc = ComputeNormalizedDeviceCoordinatesWithZ(pos, GetWorldToHClipMatrix());
                    if (any(ndc.xy < 0.0) || any(ndc.xy > 1.0)) break;
                    float rayEye = LinearEyeDepth(pos, GetWorldToViewMatrix());
                    float sceneEye = LinearEyeDepth(SampleSceneDepth(ndc.xy), _ZBufferParams);
                    float gap = rayEye - sceneEye;
                    if (gap > 0 && gap < thickness * (1.0 + travelled * 0.05))
                    {
                        // Binary search between the last miss and this hit.
                        float lo = prev, hi = travelled;
                        [unroll] for (int b = 0; b < 4; ++b)
                        {
                            float mid = 0.5 * (lo + hi);
                            float3 mp = positionWS + dir * mid;
                            float3 mn = ComputeNormalizedDeviceCoordinatesWithZ(mp, GetWorldToHClipMatrix());
                            float me = LinearEyeDepth(SampleSceneDepth(mn.xy), _ZBufferParams);
                            if (LinearEyeDepth(mp, GetWorldToViewMatrix()) > me) hi = mid; else lo = mid;
                        }
                        hitT = hi;
                        break;
                    }
                    prev = travelled;
                    travelled += step;
                }
                if (hitT < 0) return 0;
                float3 hp = positionWS + dir * hitT;
                float2 uv = ComputeNormalizedDeviceCoordinatesWithZ(hp, GetWorldToHClipMatrix()).xy;
                float2 edge = saturate(min(uv, 1 - uv) * 8.0);
                float conf = edge.x * edge.y * saturate(facing * 4.0) * (1 - saturate(hitT / distance));
                return float4(SampleSceneColor(uv), conf);
            }

            half4 frag(V i, bool frontFace : SV_IsFrontFace) : SV_Target
            {
                float4 l0 = Look(i.body, 0), l1 = Look(i.body, 1), l2 = Look(i.body, 2), l3 = Look(i.body, 3);
                float4 l4 = Look(i.body, 4), l5 = Look(i.body, 5), l6 = Look(i.body, 6), l7 = Look(i.body, 7);
                float3 view = normalize(GetCameraPositionWS() - i.positionWS);
                // info.zw is the flow as (forward, right); world is x right, z forward.
                float2 flow = float2(i.info.w, i.info.z);
                float3 n = normalize(i.normalWS + Ripples(i.positionWS.xz, flow, l4.z, l4.w, l4.y, l7.z, l7.w));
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

                float3 reflection = GlossyEnvironmentReflection(reflect(-view, n), i.positionWS, l4.x, 1.0, screenUV);
                float3 sunDir = sun.direction;
                float3 r = reflect(-view, n);
                float spec = pow(saturate(dot(r, sunDir)), lerp(900, 60, l4.x)) * (3.0 / max(l4.x, 0.05)) * 0.1;
                reflection += sunLight * spec * sun.shadowAttenuation;
                // Screen-space reflection replaces the probe where the ray hits something on screen.
                if (l6.z > 0 && !below)
                {
                    float4 ssr = ScreenSpaceReflection(i.positionWS, r, i.positionCS.xy, l6.w, (int)l7.x, l7.y);
                    reflection = lerp(reflection, ssr.rgb, ssr.a * l6.z * saturate(1 - l4.x * 1.5));
                }

                if (below)
                {
                    // Seen from underneath: the medium itself, lit from above, plus the sky through the surface.
                    float3 ext = l0.rgb + l1.rgb;
                    float3 inscatter = ambient * AgesWaterIsotropicPhase() * l0.rgb / max(ext, 1e-4) * 3.0;
                    // Snell's window: looking up steeply shows the sky, the rest the medium.
                    float3 sky = SampleSH(float3(0, 1, 0)) + sunLight * 0.5 * sun.shadowAttenuation;
                    float window = saturate((dot(view, float3(0, -1, 0)) - 0.66) * 6.0);
                    return half4(lerp(inscatter, sky * exp(-ext * 2.0), window), 1);
                }

                float2 sceneUV = screenUV;
                float sceneEye = LinearEyeDepth(SampleSceneDepth(sceneUV), _ZBufferParams);
                float volume = max(sceneEye - surfaceEye, 0);

                // Refraction, weakened with the thickness of the water (UE: 30 cm).
                float ior = l2.w;
                float3 refracted = refract(-view, n, 1.0 / ior);
                // The bend is a view-space angle: scale it to the screen at the surface's distance.
                float3 bendView = mul((float3x3)UNITY_MATRIX_V, refracted + view);
                float2 bend = bendView.xy / max(surfaceEye, 0.1) * l1.w * saturate(volume / 0.3);
                float2 bentUV = clamp(screenUV + bend * float2(0.5, -0.5) * float2(UNITY_MATRIX_P._m00, UNITY_MATRIX_P._m11), 0.001, 0.999);
                float bentEye = LinearEyeDepth(SampleSceneDepth(bentUV), _ZBufferParams);
                if (bentEye > surfaceEye) { sceneUV = bentUV; sceneEye = bentEye; volume = max(bentEye - surfaceEye, 0); }
                float3 behind = SampleSceneColor(sceneUV);

                // Depth of the scene point below the water top, for the light that reaches it.
                float3 rayDir = normalize(i.positionWS - GetCameraPositionWS());
                float3 scenePos = GetCameraPositionWS() + rayDir * (sceneEye / max(dot(rayDir, -UNITY_MATRIX_V[2].xyz), 1e-3));
                float toTop = max(i.positionWS.y - scenePos.y, 0);

                // Caustics: light focused by the surface, on what lies under shallow water. The
                // sun ray to the scene point crosses the surface at q; the pattern is read there.
                if (l5.z > 0 && volume > 0.02)
                {
                    float3 L = sunDir;
                    float3 q = scenePos + L * (toTop / max(L.y, 0.25));
                    float3 qn = float3(0, 1, 0) + Ripples(q.xz, flow, l4.z, l4.w, l4.y * 3.0, l7.z, l7.w);
                    float2 warp = qn.xz * 0.6;
                    float caustic = Caustic((q.xz + warp) * l5.w, _AgesWaterTime * l6.x);
                    float depthFade = exp(-toTop / max(l6.y, 0.1));
                    float edgeFade = saturate(volume * 4.0);
                    float sunUp = saturate(L.y * 3.0);
                    behind += behind * caustic * l5.z * depthFade * edgeFade * sunUp * sun.shadowAttenuation * sunLight;
                }

                AgesWaterMedium m;
                m.scattering = l0.rgb;
                m.absorption = l1.rgb;
                m.phaseG = l0.w;
                m.colorScaleBehind = lerp(1.0, l2.rgb, saturate(volume * 0.02));
                float3 sunIlluminance = sunLight * 3.14159;
                float3 ambientIlluminance = ambient * 3.14159;
                float cosPhase = dot(sunDir, refracted);
                AgesWaterVolumeResult vol = AgesWaterEvaluateVolume(m, volume, behind, toTop, sunIlluminance, ambientIlluminance,
                    sun.shadowAttenuation * sun.distanceAttenuation, cosPhase, fresnel.xxx);

                float3 color = vol.luminance + reflection * fresnel;

                // Foam at the shore and on steep crests.
                float shore = 1 - saturate(volume / max(l5.x, 0.01));
                float crest = saturate((i.info.x - l5.y) * 4) * i.attenuation;
                float foamNoise = ValueNoise(i.positionWS.xz * 3.1 + _AgesWaterTime * 0.2) * 0.6 + ValueNoise(i.positionWS.xz * 9.7 - _AgesWaterTime * 0.35) * 0.4;
                float foam = saturate((shore * 1.2 + crest) * smoothstep(0.25, 0.75, foamNoise + shore * 0.3));
                float3 foamLit = l3.rgb * (ambient + sunLight * saturate(dot(n, sunDir)) * sun.shadowAttenuation);
                color = lerp(color, foamLit, foam * l3.a);

                color = MixFog(color, ComputeFogFactor(i.positionCS.z));
                return half4(color, 1);
            }
            ENDHLSL
        }
    }
}
