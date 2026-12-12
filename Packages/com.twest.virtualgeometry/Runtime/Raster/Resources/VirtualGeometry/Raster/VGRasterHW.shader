Shader "Hidden/VirtualGeometry/RasterHW"
{
    SubShader
    {
        Pass
        {
            Name "VGRasterHW"
            ColorMask 0
            ZWrite Off
            ZTest Always
            Cull Back   // the rule of VGRasterSW; VGFacingCorner reverses two-sided back faces and mirrored instances

            HLSLPROGRAM
            #pragma target 6.6
            #pragma require int64bufferatomics
            #pragma use_dxc
            #pragma editor_sync_compilation
            #pragma vertex Vert
            #pragma fragment Frag
            #define VG_VISBUFFER_WRITE
            #define VG_DECLARE_SCENE_BUFFERS
            #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"

            StructuredBuffer<VGVisibleCluster> _VGHwClusters;
            ByteAddressBuffer _VGCounters;
            RWStructuredBuffer<uint64_t> _VGVisBuffer : register(u1);
            float _VGFrontSign;
            Texture2DArray<float4> _VGBaseMaps;   // alpha test of VG_MATERIAL_ALPHA_CLIP materials (VGGpuRaster.BaseMaps)
            SamplerState sampler_VGBaseMaps;

            struct Varyings
            {
                float4 positionCS : SV_Position;
                nointerpolation uint visId : TEXCOORD0;
                float2 uv : TEXCOORD1;
                nointerpolation uint2 alpha : TEXCOORD2; // x base-map slice (VG_INVALID_INDEX = no alpha test), y asuint(cutoff)
            };

            Varyings Vert(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
            {
                Varyings o = (Varyings)0;
                o.alpha = uint2(VG_INVALID_INDEX, 0u);
                uint slot = _VGCounters.Load(VG_CNT_HW_RANGE_BASE * 4) + instanceId;
                VGVisibleCluster visible = _VGHwClusters[slot];
                VGCluster cluster = _VGClusters[visible.clusterIndex];
                uint tri = vertexId / 3;
                if (tri >= VGClusterTriangleCount(cluster)) return o; // degenerate
                uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + tri]);
                VGInstance inst = _VGInstances[visible.instanceIndex];
                uint corner = VGFacingCorner(inst, cluster, i, vertexId % 3, _VGViewProj, _VGFrontSign);
                VGVertex v = _VGVertices[cluster.vertexOffset + i[corner]];
                float3 ws = VGTransformPoint(inst, v.position);
                o.positionCS = mul(_VGViewProj, float4(ws, 1.0));
                o.visId = VGPackVisId(slot, tri, true);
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
                // Gradients outside the branch (quad-uniform anyway: the flag is flat per triangle); the pixel footprint picks the mip.
                float2 dx = ddx(i.uv), dy = ddy(i.uv);
                [branch] if (i.alpha.x != VG_INVALID_INDEX)
                {
                    if (_VGBaseMaps.SampleGrad(sampler_VGBaseMaps, float3(i.uv, (float)i.alpha.x), dx, dy).a < asfloat(i.alpha.y))
                        discard;
                }
                VGVisBufferWrite(_VGVisBuffer, (uint2)i.positionCS.xy, i.positionCS.z, i.visId);
            }
            ENDHLSL
        }
    }
}
