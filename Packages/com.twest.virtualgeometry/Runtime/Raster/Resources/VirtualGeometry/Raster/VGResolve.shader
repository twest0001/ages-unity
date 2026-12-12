// Full-screen shading of the visibility buffer into URP's colour and depth.
Shader "Hidden/VirtualGeometry/Resolve"
{
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" }
        Pass
        {
            Name "VGResolve"
            ZWrite On
            ZTest LEqual
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHTS
            #pragma multi_compile_fragment _ _ADDITIONAL_LIGHT_SHADOWS
            #pragma multi_compile_fragment _ _SHADOWS_SOFT
            #pragma multi_compile_fragment _ _CLUSTER_LIGHT_LOOP
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BLENDING
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_BOX_PROJECTION
            #pragma multi_compile_fragment _ _REFLECTION_PROBE_ATLAS
            #pragma multi_compile_fog

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            // A full-screen draw has no per-object light data: unity_LightData would read 0, and without the cluster light
            // loop (Deferred and Forward renderers) GetMainLight() scales the sun by its z ("not culled"), so VG surfaces
            // got no sunlight at all. The main light always reaches them; per-object additional lights do not exist here.
            #define unity_LightData float4(0.0, 0.0, 1.0, 0.0)
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #define VG_DECLARE_SCENE_BUFFERS
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            StructuredBuffer<VGVisibleCluster> _VGSwClusters;
            StructuredBuffer<VGVisibleCluster> _VGHwClusters;
            ByteAddressBuffer _VGVisBuffer;
            TEXTURE2D_ARRAY(_VGBaseMaps);
            SAMPLER(sampler_VGBaseMaps);
            TEXTURE2D_ARRAY(_VGNormalMaps);   // tangent-space normal maps (Unity normal-map encoding), VGMaterial.normalMapSlice
            SAMPLER(sampler_VGNormalMaps);
            TEXTURE2D_ARRAY(_VGMaskMaps);     // linear R metallic, G occlusion, A smoothness, VGMaterial.maskMapSlice
            SAMPLER(sampler_VGMaskMaps);
            float _VGDebugView;
            float _VGFlipY;
            float4 _VGSH[7]; // ambient probe, packed like unity_SHAr..unity_SHC

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float3 Ambient(float3 n)
            {
                float4 n1 = float4(n, 1.0);
                float4 n2 = n.xyzz * n.yzzx;
                float3 c = float3(dot(_VGSH[0], n1), dot(_VGSH[1], n1), dot(_VGSH[2], n1))
                         + float3(dot(_VGSH[3], n2), dot(_VGSH[4], n2), dot(_VGSH[5], n2))
                         + _VGSH[6].rgb * (n.x * n.x - n.y * n.y);
                return max(c, 0.0);
            }

            float3 HashColor(uint v)
            {
                v *= 2654435761u;
                v ^= v >> 15;
                return float3(v & 255u, (v >> 8) & 255u, (v >> 16) & 255u) / 255.0;
            }

            void Frag(float4 positionCS : SV_Position, out half4 outColor : SV_Target, out float outDepth : SV_Depth)
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1 - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                outDepth = vis.depth;

                bool hw = VGVisIdIsHardware(vis.visId);
                uint slot = VGVisIdSlot(vis.visId);
                uint tri = VGVisIdTriangle(vis.visId);
                VGVisibleCluster visible;
                if (hw) visible = _VGHwClusters[slot];
                else visible = _VGSwClusters[slot];
                VGCluster cluster = _VGClusters[visible.clusterIndex];
                VGInstance inst = _VGInstances[visible.instanceIndex];

                int debugView = (int)_VGDebugView;
                if (debugView != 0)
                {
                    float3 d;
                    if (debugView == 1) d = HashColor(visible.clusterIndex + visible.instanceIndex * 8191u);
                    else if (debugView == 2) d = HashColor(visible.clusterIndex * 128u + tri + 1u);
                    else if (debugView == 3) d = HashColor(VGClusterLodLevel(cluster) + 1u);
                    else if (debugView == 4) d = hw ? float3(1, 0.1, 0.1) : float3(0.1, 1, 0.1);
                    else d = saturate(pow(abs(vis.depth), 0.25));
                    outColor = half4(d, 1);
                    return;
                }

                uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + tri]);
                VGVertex v0 = _VGVertices[cluster.vertexOffset + i.x];
                VGVertex v1 = _VGVertices[cluster.vertexOffset + i.y];
                VGVertex v2 = _VGVertices[cluster.vertexOffset + i.z];
                float3 w0 = VGTransformPoint(inst, v0.position);
                float3 w1 = VGTransformPoint(inst, v1.position);
                float3 w2 = VGTransformPoint(inst, v2.position);
                float3 h0 = mul(_VGViewProj, float4(w0, 1.0)).xyw;
                float3 h1 = mul(_VGViewProj, float4(w1, 1.0)).xyw;
                float3 h2 = mul(_VGViewProj, float4(w2, 1.0)).xyw;

                // Perspective-correct barycentrics from 2D homogeneous edge functions, plus pixel derivatives.
                float2 ndc = float2((px.x + 0.5) * _VGViewport.z * 2.0 - 1.0, 1.0 - (px.y + 0.5) * _VGViewport.w * 2.0);
                float3 c0 = cross(h1, h2), c1 = cross(h2, h0), c2 = cross(h0, h1);
                float3 p = float3(ndc, 1.0);
                float3 e = float3(dot(c0, p), dot(c1, p), dot(c2, p));
                float3 dex = float3(c0.x, c1.x, c2.x) * (2.0 * _VGViewport.z);
                float3 dey = float3(c0.y, c1.y, c2.y) * (-2.0 * _VGViewport.w);
                float invSum = 1.0 / (e.x + e.y + e.z);
                float3 b = e * invSum;
                float3 dbx = (dex - b * (dex.x + dex.y + dex.z)) * invSum;
                float3 dby = (dey - b * (dey.x + dey.y + dey.z)) * invSum;

                float3 positionWS = b.x * w0 + b.y * w1 + b.z * w2;
                float3 normalOS = b.x * VGDecodeOctNormal(v0.normalOct) + b.y * VGDecodeOctNormal(v1.normalOct) + b.z * VGDecodeOctNormal(v2.normalOct);
                float3 normalWS = VGTransformNormal(inst, normalOS);

                VGMaterial material = _VGMaterials[inst.materialBase + VGClusterMaterialSlot(cluster)];
                // The back of a two-sided surface is lit with its normal turned to the viewer (URP Lit's two-sided normal mode: flip).
                bool backFace = (material.flags & VG_MATERIAL_TWO_SIDED) != 0 && dot(normalWS, _WorldSpaceCameraPos - positionWS) < 0.0;

                // Map UVs (UV0 with the material's tiling) and their pixel derivatives, shared by every map.
                float2 uvScale = any(material.uvScaleOffset.xy != 0.0) ? material.uvScaleOffset.xy : float2(1.0, 1.0);
                float2 uv = VGMaterialUV(material, b.x * v0.uv + b.y * v1.uv + b.z * v2.uv);
                float2 dx = (dbx.x * v0.uv + dbx.y * v1.uv + dbx.z * v2.uv) * uvScale;
                float2 dy = (dby.x * v0.uv + dby.y * v1.uv + dby.z * v2.uv) * uvScale;

                if (material.normalMapSlice != VG_INVALID_INDEX)
                {
                    // Tangent frame: the vertices' (MikkTSpace from the source mesh, or generated by the builder), else one
                    // per triangle from its positions and UVs. Bitangent as URP: cross(n, t) * sign * odd-negative-scale sign.
                    float4 tangentOS;
                    if (VGVertexHasTangent(v0) && VGVertexHasTangent(v1) && VGVertexHasTangent(v2))
                    {
                        float4 t0 = VGVertexTangent(v0), t1 = VGVertexTangent(v1), t2 = VGVertexTangent(v2);
                        tangentOS = float4(b.x * t0.xyz + b.y * t1.xyz + b.z * t2.xyz, t0.w);
                    }
                    else tangentOS = VGTriangleTangent(v0.position, v1.position, v2.position, v0.uv * uvScale, v1.uv * uvScale, v2.uv * uvScale);
                    float3 tangentWS = VGTransformDirection(inst, tangentOS.xyz);
                    tangentWS -= normalWS * dot(normalWS, tangentWS);
                    if (dot(tangentWS, tangentWS) > 1e-12)
                    {
                        tangentWS = normalize(tangentWS);
                        float bitangentSign = tangentOS.w * (VGInstanceMirrored(inst) ? -1.0 : 1.0);
                        float3 bitangentWS = cross(normalWS, tangentWS) * bitangentSign;
                        float3 normalTS = UnpackNormalScale(SAMPLE_TEXTURE2D_ARRAY_GRAD(_VGNormalMaps, sampler_VGNormalMaps, uv, material.normalMapSlice, dx, dy), material.normalScale);
                        normalWS = NormalizeNormalPerPixel(TransformTangentToWorld(normalTS, half3x3(tangentWS, bitangentWS, normalWS)));
                    }
                }
                if (backFace) normalWS = -normalWS;

                float4 baseColor = material.baseColor;
                if (material.baseMapSlice != VG_INVALID_INDEX)
                    baseColor *= SAMPLE_TEXTURE2D_ARRAY_GRAD(_VGBaseMaps, sampler_VGBaseMaps, uv, material.baseMapSlice, dx, dy);
                float occlusion = 1.0;
                if (material.maskMapSlice != VG_INVALID_INDEX)
                {
                    // As URP Lit with a metallic map (metallic R, smoothness A x _Smoothness) and an occlusion map (G).
                    float4 mask = SAMPLE_TEXTURE2D_ARRAY_GRAD(_VGMaskMaps, sampler_VGMaskMaps, uv, material.maskMapSlice, dx, dy);
                    material.metallic = mask.r;
                    material.smoothness *= mask.a;
                    occlusion = lerp(1.0, mask.g, material.occlusionStrength); // URP LerpWhiteTo
                }

                InputData input = (InputData)0;
                input.positionWS = positionWS;
                input.positionCS = float4(positionCS.xy, vis.depth, positionCS.w);
                input.normalWS = normalWS;
                input.viewDirectionWS = GetWorldSpaceNormalizeViewDir(positionWS);
                input.bakedGI = Ambient(normalWS);
                input.normalizedScreenSpaceUV = GetNormalizedScreenSpaceUV(positionCS);
            #if defined(_MAIN_LIGHT_SHADOWS_SCREEN)
                // A screen-space main-light shadow (URP's or virtual shadow maps') is looked up at this pixel, as URP Lit
                // does with ComputeScreenPos; the cascade matrix would give a position that is not on the screen.
                input.shadowCoord = float4(input.normalizedScreenSpaceUV, 0.0, 1.0);
            #else
                input.shadowCoord = TransformWorldToShadowCoord(positionWS);
            #endif
                input.shadowMask = half4(1, 1, 1, 1);
                input.preExposureMultiplier = 1;

                SurfaceData surface = (SurfaceData)0;
                surface.albedo = baseColor.rgb;
                surface.metallic = material.metallic;
                surface.smoothness = material.smoothness;
                surface.occlusion = 1;
                surface.alpha = 1;
                surface.occlusion = occlusion; // mask map G (1 without one)

                half4 color = UniversalFragmentPBR(input, surface);
                color.rgb = MixFog(color.rgb, InitializeInputDataFog(float4(positionWS, 1.0), 0));
                outColor = half4(color.rgb, 1);
            }
            ENDHLSL
        }

        // Pass 1: vis-buffer depth only (VGGpuRaster.RecordDepthExport, into URP's prepass depth texture).
        Pass
        {
            Name "VGDepth"
            ColorMask 0
            ZWrite On
            ZTest LEqual
            Cull Off

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Depth
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }

        // Pass 2: the same depth written as colour into a colour-format depth texture (URP makes one when a depth-normals
        // prepass or MSAA is in play), keeping the nearer of the existing value and VG's.
        Pass
        {
            Name "VGDepthColorMax"
            ColorMask R
            ZWrite Off
            ZTest Always
            Cull Off
            BlendOp Max
            Blend One One

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Target
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }

        // Pass 3: the same depth written as colour into a colour-format depth texture (URP makes one when a depth-normals
        // prepass or MSAA is in play), keeping the nearer of the existing value and VG's.
        Pass
        {
            Name "VGDepthColorMin"
            ColorMask R
            ZWrite Off
            ZTest Always
            Cull Off
            BlendOp Min
            Blend One One

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            ByteAddressBuffer _VGVisBuffer;
            float _VGFlipY;

            float4 Vert(uint id : SV_VertexID) : SV_Position
            {
                return float4((id << 1 & 2) * 2.0 - 1.0, (id & 2) * 2.0 - 1.0, 0.0, 1.0);
            }

            float Frag(float4 positionCS : SV_Position) : SV_Target
            {
                uint2 px = (uint2)positionCS.xy;
                if (_VGFlipY > 0.5) px.y = (uint)_VGViewport.y - 1u - px.y;
                VGVisSample vis = VGVisBufferLoad(_VGVisBuffer, px);
                if (!vis.covered) discard;
                return vis.depth;
            }
            ENDHLSL
        }
    }
}
