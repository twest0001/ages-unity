// CONTRACT FILE (lead-owned). Everything a backend needs to record one view's passes.
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace VirtualGeometry
{
    public sealed class VGFrameContext
    {
        public Camera Camera;
        public UniversalCameraData CameraData;
        public VGViewResources View;
        public VGSettings Settings;

        public int Width, Height;
        public Matrix4x4 ViewMatrix;
        public Matrix4x4 GpuProjection;  // GL.GetGPUProjectionMatrix(proj, renderIntoTexture: true): reversed Z
        public Matrix4x4 ViewProj;       // GpuProjection * ViewMatrix
        public Matrix4x4 PrevViewProj;
        public Vector3 CameraPositionWS;
        public float NearPlane;
        public float LodScale;           // VGLodMath.LodScale
        public int InstanceCount, ClusterCount;
        /// <summary>World-space culling planes (xyz normal, w distance, inside positive) for views that are not the
        /// camera, such as a shadow cascade. Null = the camera frustum.</summary>
        public Vector4[] CullPlanes;
        /// <summary>World-space LOD error every cluster may have regardless of distance (a shadow cascade's texel
        /// budget); 0 = the camera's pixel rule only. Reset by Setup.</summary>
        public float LodFloorWS;
        /// <summary>Shadow views: world-space planes (xyz normal, w distance, inside positive) of the volume whose
        /// shadows matter (the camera frustum to the shadow distance, widened by the filter footprint), and in
        /// <see cref="ShadowSweepWS"/> the direction shadows travel (away from the light). Casters that cannot reach the
        /// volume along that direction are culled. Null = no receiver test. Reset by Setup.</summary>
        public Vector4[] ReceiverPlanes;
        /// <summary>0 = one hardware-list entry per cluster (drawn as MaxClusterTriangles * 3 vertices). Else each cluster
        /// gets one entry per this many triangles, with the chunk index in instanceIndex bits 30-31
        /// (VGConstants.HwChunkShift); the draw args then hold this many triangles' vertices. Reset by Setup.</summary>
        public int HwChunkTriangles;
        public Vector3 ShadowSweepWS;

        // RenderGraph handles (imported each frame). Declare usage with builder.UseBuffer(handle, AccessFlags.X).
        public BufferHandle Clusters, Vertices, Triangles, Instances, Materials, MeshInfo, InstanceSpheres;
        public BufferHandle SwClusters, HwClusters, Counters, Args, VisBuffer;

        public void Setup(RenderGraph rg, UniversalCameraData cameraData, VGViewResources view, VGSettings settings)
        {
            CameraData = cameraData;
            Camera = cameraData.camera;
            View = view;
            Settings = settings;
            CullPlanes = null;
            LodFloorWS = 0f;
            ReceiverPlanes = null;
            HwChunkTriangles = 0;
            var desc = cameraData.cameraTargetDescriptor;
            Width = desc.width; Height = desc.height;
            ViewMatrix = cameraData.GetViewMatrix();
            Matrix4x4 proj = cameraData.GetProjectionMatrix();
            GpuProjection = GL.GetGPUProjectionMatrix(proj, true);
            ViewProj = GpuProjection * ViewMatrix;
            PrevViewProj = view.HistoryValid ? view.PrevViewProj : ViewProj;
            CameraPositionWS = Camera.transform.position;
            NearPlane = Camera.nearClipPlane;
            LodScale = VGLodMath.LodScale(proj, Height);
            InstanceCount = VGScene.InstanceCount;
            ClusterCount = VGScene.ClusterCount;

            Clusters = rg.ImportBuffer(VGScene.ClusterBuffer);
            Vertices = rg.ImportBuffer(VGScene.VertexBuffer);
            Triangles = rg.ImportBuffer(VGScene.TriangleBuffer);
            Instances = rg.ImportBuffer(VGScene.InstanceBuffer);
            Materials = rg.ImportBuffer(VGScene.MaterialBuffer);
            MeshInfo = rg.ImportBuffer(VGScene.MeshInfoBuffer);
            InstanceSpheres = rg.ImportBuffer(VGScene.InstanceSphereBuffer);
            SwClusters = rg.ImportBuffer(view.SwClusters);
            HwClusters = rg.ImportBuffer(view.HwClusters);
            Counters = rg.ImportBuffer(view.Counters);
            Args = rg.ImportBuffer(view.Args);
            VisBuffer = rg.ImportBuffer(view.VisBuffer);
        }

        Vector4 Viewport => new Vector4(Width, Height, 1f / Mathf.Max(1, Width), 1f / Mathf.Max(1, Height));
        Vector4 LodParams => new Vector4(LodScale, Settings.lodThresholdPx, Settings.swMaxExtentPx, View.FrameIndex);
        Vector4 SceneCounts => new Vector4(InstanceCount, ClusterCount, View.MaxVisibleClusters, View.HistoryValid ? 1 : 0);

        /// <summary>Sets the _VG* view constants on a compute shader (call inside a compute pass's render func).</summary>
        public void SetViewConstants(ComputeCommandBuffer cmd, ComputeShader cs)
        {
            cmd.SetComputeMatrixParam(cs, VGShaderIds.ViewProj, ViewProj);
            cmd.SetComputeMatrixParam(cs, VGShaderIds.PrevViewProj, PrevViewProj);
            cmd.SetComputeVectorParam(cs, VGShaderIds.CameraPosWS, new Vector4(CameraPositionWS.x, CameraPositionWS.y, CameraPositionWS.z, NearPlane));
            cmd.SetComputeVectorParam(cs, VGShaderIds.Viewport, Viewport);
            cmd.SetComputeVectorParam(cs, VGShaderIds.LodParams, LodParams);
            cmd.SetComputeVectorParam(cs, VGShaderIds.SceneCounts, SceneCounts);
        }

        /// <summary>Same constants for raster/fullscreen materials (pass the block to DrawProcedural*).</summary>
        public void SetViewConstants(MaterialPropertyBlock mpb)
        {
            mpb.SetMatrix(VGShaderIds.ViewProj, ViewProj);
            mpb.SetMatrix(VGShaderIds.PrevViewProj, PrevViewProj);
            mpb.SetVector(VGShaderIds.CameraPosWS, new Vector4(CameraPositionWS.x, CameraPositionWS.y, CameraPositionWS.z, NearPlane));
            mpb.SetVector(VGShaderIds.Viewport, Viewport);
            mpb.SetVector(VGShaderIds.LodParams, LodParams);
            mpb.SetVector(VGShaderIds.SceneCounts, SceneCounts);
        }
    }
}
