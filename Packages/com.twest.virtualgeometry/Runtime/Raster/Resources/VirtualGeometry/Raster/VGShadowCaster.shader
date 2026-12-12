Shader "Hidden/VirtualGeometry/ShadowCaster"
{
    SubShader
    {
        // Pass 0: virtual geometry clusters into a shadow cascade (VGShadowPass, indirect draw).
        Pass
        {
            Name "VGShadowClusters"
            ColorMask 0
            ZWrite On
            ZTest LEqual
            Cull Back

            HLSLPROGRAM
            #pragma target 4.5
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #define VG_DECLARE_SCENE_BUFFERS
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            StructuredBuffer<VGVisibleCluster> _VGHwClusters;
            ByteAddressBuffer _VGCounters;
            float4x4 _VGShadowViewProj;
            float4 _VGShadowBias;     // x depth bias, y normal bias (ShadowUtils.GetShadowBias)
            float4 _VGLightDirection; // towards the light
            float _VGFrontSign;       // of the cascade's GPU projection (VGFacingCorner)
            uint _VGHwChunkTriangles; // triangles per hardware entry (VGFrameContext.HwChunkTriangles); 0 = whole clusters
            TEXTURE2D_ARRAY(_VGBaseMaps);   // alpha test of VG_MATERIAL_ALPHA_CLIP materials (VGGpuRaster.BaseMaps)
            SAMPLER(sampler_VGBaseMaps);

            struct Varyings
            {
                float4 positionCS : SV_Position;
                float2 uv : TEXCOORD0;
                nointerpolation uint2 alpha : TEXCOORD1; // x base-map slice (VG_INVALID_INDEX = no alpha test), y asuint(cutoff)
            };

            Varyings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                Varyings o = (Varyings)0;
                o.alpha = uint2(VG_INVALID_INDEX, 0u);
                uint slot = _VGCounters.Load(VG_CNT_HW_RANGE_BASE * 4) + instanceId;
                VGVisibleCluster visible = _VGHwClusters[slot];
                uint chunk = visible.instanceIndex >> VG_HW_CHUNK_SHIFT;
                visible.instanceIndex &= (1u << VG_HW_CHUNK_SHIFT) - 1u;
                VGCluster cluster = _VGClusters[visible.clusterIndex];
                uint tri = chunk * _VGHwChunkTriangles + vertexId / 3;
                if (tri >= VGClusterTriangleCount(cluster)) return o; // degenerate
                uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + tri]);
                VGInstance inst = _VGInstances[visible.instanceIndex];
                // Faces as the camera's rasterisers do: two-sided materials cast from both faces, mirrored instances stay right.
                uint corner = VGFacingCorner(inst, cluster, i, vertexId % 3, _VGShadowViewProj, _VGFrontSign);
                VGVertex v = _VGVertices[cluster.vertexOffset + i[corner]];
                float3 ws = VGTransformPoint(inst, v.position);
                float3 n = VGTransformNormal(inst, VGDecodeOctNormal(v.normalOct));

                // URP's caster bias (depth bias along the light, inset along the normal at grazing angles).
                float3 l = _VGLightDirection.xyz;
                ws += l * _VGShadowBias.x + n * ((1.0 - saturate(dot(l, n))) * _VGShadowBias.y);
                float4 positionCS = mul(_VGShadowViewProj, float4(ws, 1.0));
            #if UNITY_REVERSED_Z
                positionCS.z = min(positionCS.z, positionCS.w * UNITY_NEAR_CLIP_VALUE);
            #else
                positionCS.z = max(positionCS.z, positionCS.w * UNITY_NEAR_CLIP_VALUE);
            #endif
                o.positionCS = positionCS;
                uint slice; float cutoff; float4 st;
                if (VGClusterAlphaClip(inst, cluster, slice, cutoff, st))
                {
                    o.uv = v.uv * st.xy + st.zw;
                    o.alpha = uint2(slice, asuint(cutoff));
                }
                return o;
            }

            void Frag(Varyings i)
            {
                // Gradients outside the branch (the flag is flat per triangle); the texel footprint picks the mip.
                float2 dx = ddx(i.uv), dy = ddy(i.uv);
                [branch] if (i.alpha.x != VG_INVALID_INDEX)
                {
                    if (SAMPLE_TEXTURE2D_ARRAY_GRAD(_VGBaseMaps, sampler_VGBaseMaps, i.uv, i.alpha.x, dx, dy).a < asfloat(i.alpha.y))
                        discard;
                }
            }
            ENDHLSL
        }

        // Pass 1: the stand-in caster that only makes URP render a shadow map (see VGShadowPass.SubmitCasterBounds).
        Pass
        {
            Name "VGShadowBounds"
            Tags { "LightMode" = "ShadowCaster" }
            ColorMask 0

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            float4 Vert() : SV_Position { return float4(0.0, 0.0, 0.0, 1.0); }
            void Frag() {}
            ENDHLSL
        }
    }
}
