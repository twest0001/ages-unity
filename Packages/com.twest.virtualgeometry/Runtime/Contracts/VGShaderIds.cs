// CONTRACT FILE (lead-owned). Shader property names shared by all tracks. HLSL declarations: VGCommon.hlsl.
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// GPU buffers and constants. Formats:
    ///   _VGClusters        StructuredBuffer&lt;VGCluster&gt;        stride 96   (scene, absolute offsets)
    ///   _VGVertices        StructuredBuffer&lt;VGVertex&gt;         stride 32   (scene)
    ///   _VGTriangles       StructuredBuffer&lt;uint&gt;             stride 4    (scene, packed i0|i1&lt;&lt;8|i2&lt;&lt;16)
    ///   _VGInstances       StructuredBuffer&lt;VGInstance&gt;       stride 144  (scene)
    ///   _VGMaterials       StructuredBuffer&lt;VGMaterial&gt;       stride 80   (scene)
    ///   _VGMeshInfo        StructuredBuffer&lt;VGMeshInfo&gt;       stride 16   (scene, per mesh; culling only)
    ///   _VGInstanceSpheres StructuredBuffer&lt;float4&gt;           stride 16   (scene, per instance world sphere; culling only)
    ///   _VGSwClusters      (RW)StructuredBuffer&lt;VGVisibleCluster&gt; stride 8, capacity _VGSceneCounts.z (per view)
    ///   _VGHwClusters      (RW)StructuredBuffer&lt;VGVisibleCluster&gt; stride 8, capacity _VGSceneCounts.z (per view)
    ///   _VGCounters        (RW)ByteAddressBuffer, 32 uint words (VGConstants.Cnt*)            (per view)
    ///   _VGArgs            IndirectArguments|Raw, 32 uint words (VGConstants.Args*)          (per view)
    ///   _VGVisBuffer       (RW)ByteAddressBuffer, width*height*8 bytes, row-major, pixel (0,0) = SV_Position (0.5,0.5) (per view)
    /// Constants (set per pass by VGFrameContext.SetViewConstants):
    ///   _VGViewProj, _VGPrevViewProj  float4x4  GPU (reversed-Z, render-into-texture) view-projection, this / last frame
    ///   _VGCameraPosWS     float4  xyz camera position, w near plane
    ///   _VGViewport        float4  width, height, 1/width, 1/height
    ///   _VGLodParams       float4  x lodScale (px per unit at distance 1), y lodThresholdPx, z swMaxExtentPx, w frameIndex
    ///   _VGSceneCounts     float4  (exact integers) x instanceCount, y clusterCount, z maxVisibleClusters, w 1 if history (prev HZB) is valid
    /// </summary>
    public static class VGShaderIds
    {
        public static readonly int Clusters = Shader.PropertyToID("_VGClusters");
        public static readonly int Vertices = Shader.PropertyToID("_VGVertices");
        public static readonly int Triangles = Shader.PropertyToID("_VGTriangles");
        public static readonly int Instances = Shader.PropertyToID("_VGInstances");
        public static readonly int Materials = Shader.PropertyToID("_VGMaterials");
        public static readonly int MeshInfo = Shader.PropertyToID("_VGMeshInfo");
        public static readonly int InstanceSpheres = Shader.PropertyToID("_VGInstanceSpheres");
        public static readonly int SwClusters = Shader.PropertyToID("_VGSwClusters");
        public static readonly int HwClusters = Shader.PropertyToID("_VGHwClusters");
        public static readonly int Counters = Shader.PropertyToID("_VGCounters");
        public static readonly int Args = Shader.PropertyToID("_VGArgs");
        public static readonly int VisBuffer = Shader.PropertyToID("_VGVisBuffer");

        public static readonly int ViewProj = Shader.PropertyToID("_VGViewProj");
        public static readonly int PrevViewProj = Shader.PropertyToID("_VGPrevViewProj");
        public static readonly int CameraPosWS = Shader.PropertyToID("_VGCameraPosWS");
        public static readonly int Viewport = Shader.PropertyToID("_VGViewport");
        public static readonly int LodParams = Shader.PropertyToID("_VGLodParams");
        public static readonly int SceneCounts = Shader.PropertyToID("_VGSceneCounts");
    }
}
