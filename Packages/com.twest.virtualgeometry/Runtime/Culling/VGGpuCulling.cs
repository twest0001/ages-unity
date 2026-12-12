using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;

namespace VirtualGeometry.Culling
{
    /// <summary>GPU instance/cluster culling, LOD cut, SW/HW split and two-phase HZB occlusion.</summary>
    public sealed class VGGpuCulling : IVGCullingBackend
    {
        const string ResourcePath = "VirtualGeometry/Culling/";
        // Private words of _VGArgs (see VGCull.compute), as byte offsets.
        const uint ArgsClusterCull = 8 * 4, ArgsPostInstances = 12 * 4, ArgsPostClusters = 16 * 4;

        static readonly int Batches = Shader.PropertyToID("_VGBatches");
        static readonly int OccludedInstances = Shader.PropertyToID("_VGOccludedInstances");
        static readonly int OccludedClusters = Shader.PropertyToID("_VGOccludedClusters");
        static readonly int Hzb = Shader.PropertyToID("_VGHzb");
        static readonly int HzbSize = Shader.PropertyToID("_VGHzbSize");
        static readonly int HzbSrc = Shader.PropertyToID("_VGHzbSrc");
        static readonly int HzbDst = Shader.PropertyToID("_VGHzbDst");
        static readonly int HzbMipSize = Shader.PropertyToID("_VGHzbMipSize");
        static readonly int CullPlanes = Shader.PropertyToID("_VGCullPlanes");
        static readonly int PostPhase = Shader.PropertyToID("_VGPostPhase");
        static readonly int FinalPhase = Shader.PropertyToID("_VGFinalPhase");
        static readonly int LodFeedback = Shader.PropertyToID("_VGLodFeedback");
        static readonly int BatchCapacity = Shader.PropertyToID("_VGBatchCapacity");
        static readonly int WallDepth = Shader.PropertyToID("_VGDebugWallDepth");
        static readonly int LodFloor = Shader.PropertyToID("_VGLodFloorWS");
        static readonly int LodRange = Shader.PropertyToID("_VGLodRange");
        static readonly int Spheres = Shader.PropertyToID("_VGSpheres");
        static readonly int ReceiverPlanes = Shader.PropertyToID("_VGReceiverPlanes");
        static readonly int ShadowSweep = Shader.PropertyToID("_VGShadowSweep");
        static readonly int HwChunkTriangles = Shader.PropertyToID("_VGHwChunkTriangles");

        readonly ComputeShader m_Cull, m_Hzb, m_Debug;
        readonly int m_Reset, m_InstanceMain, m_ResetPost, m_InstancePost, m_PrepareArgs, m_ClusterCull, m_OccludedCull, m_Finalize, m_RewindPost;
        readonly Plane[] m_Planes = new Plane[6];
        int m_SceneVersion = -1;
        long m_BatchCapacity;

        public VGGpuCulling()
        {
            m_Cull = Resources.Load<ComputeShader>(ResourcePath + "VGCull");
            m_Hzb = Resources.Load<ComputeShader>(ResourcePath + "VGHzb");
            m_Debug = Resources.Load<ComputeShader>(ResourcePath + "VGCullingDebug");
            m_Reset = m_Cull.FindKernel("Reset");
            m_InstanceMain = m_Cull.FindKernel("InstanceCullMain");
            m_ResetPost = m_Cull.FindKernel("ResetPost");
            m_InstancePost = m_Cull.FindKernel("InstanceCullPost");
            m_PrepareArgs = m_Cull.FindKernel("PrepareClusterArgs");
            m_ClusterCull = m_Cull.FindKernel("ClusterCull");
            m_OccludedCull = m_Cull.FindKernel("OccludedClusterCull");
            m_Finalize = m_Cull.FindKernel("Finalize");
            m_RewindPost = m_Cull.FindKernel("RewindPost");
        }

        public bool HasPostPhase => true;

        sealed class CullData
        {
            public VGGpuCulling Self;
            public VGFrameContext Ctx;
            public VGCullingState State;
            public TextureHandle Hzb;
            public bool Post, Final;
            public readonly Vector4[] Planes = new Vector4[6];
            public readonly Vector4[] ReceiverPlanes = new Vector4[6];
            public Vector4 Sweep; // xyz direction shadows travel, w 1 = receiver test on
        }

        sealed class HzbData
        {
            public VGGpuCulling Self;
            public VGFrameContext Ctx;
            public VGCullingState State;
            public TextureHandle Hzb;
            public bool Final;
        }

        VGCullingState State(VGFrameContext ctx)
        {
            if (m_SceneVersion != VGScene.Version)
            {
                m_SceneVersion = VGScene.Version;
                long batches = 0;
                foreach (var i in VGScene.Instances) batches += (i.clusterCount + 63) / 64;
                m_BatchCapacity = batches; // capped by VGCullingState.MaxBatches
            }
            if (!(ctx.View.CullingState is VGCullingState state))
            {
                ctx.View.CullingState?.Dispose();
                ctx.View.CullingState = state = new VGCullingState();
            }
            state.Ensure(ctx.View, ctx.InstanceCount, m_BatchCapacity);
            return state;
        }

        public void RecordCull(RenderGraph rg, VGFrameContext ctx, VGPhase phase)
        {
            var state = State(ctx);
            if (ctx.CullPlanes == null) VGCullingDebug.LastView = ctx.View;
            if (phase == VGPhase.Main) state.RequestFeedback(ctx.View, ctx.Settings, ctx.Camera, ctx.CullPlanes != null);

            using var builder = rg.AddComputePass<CullData>(phase == VGPhase.Main ? "VG Cull Main" : "VG Cull Post", out var data);
            data.Self = this;
            data.Ctx = ctx;
            data.State = state;
            data.Post = phase == VGPhase.Post;
            // Views with their own planes (shadow cascades) only run Main; the camera's last phase is Post.
            data.Final = data.Post || ctx.CullPlanes != null;
            data.Hzb = rg.ImportTexture(state.Hzb);
            if (ctx.ReceiverPlanes != null && ctx.Settings.shadowReceiverCulling)
            {
                System.Array.Copy(ctx.ReceiverPlanes, data.ReceiverPlanes, 6);
                data.Sweep = new Vector4(ctx.ShadowSweepWS.x, ctx.ShadowSweepWS.y, ctx.ShadowSweepWS.z, 1f);
            }
            else data.Sweep = Vector4.zero;
            if (ctx.CullPlanes != null) System.Array.Copy(ctx.CullPlanes, data.Planes, 6);
            else
            {
                GeometryUtility.CalculateFrustumPlanes(ctx.Camera, m_Planes);
                for (int i = 0; i < 6; i++)
                {
                    Vector3 n = m_Planes[i].normal;
                    data.Planes[i] = new Vector4(n.x, n.y, n.z, m_Planes[i].distance);
                }
            }

            builder.UseBuffer(ctx.Clusters, AccessFlags.Read);
            builder.UseBuffer(ctx.Instances, AccessFlags.Read);
            builder.UseBuffer(ctx.MeshInfo, AccessFlags.Read);
            builder.UseBuffer(ctx.InstanceSpheres, AccessFlags.Read);
            builder.UseBuffer(ctx.SwClusters, AccessFlags.ReadWrite);
            builder.UseBuffer(ctx.HwClusters, AccessFlags.ReadWrite);
            builder.UseBuffer(ctx.Counters, AccessFlags.ReadWrite);
            builder.UseBuffer(ctx.Args, AccessFlags.ReadWrite);
            builder.UseTexture(data.Hzb, AccessFlags.Read);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (CullData d, ComputeGraphContext c) => d.Self.ExecuteCull(d, c.cmd));
        }

        void ExecuteCull(CullData d, ComputeCommandBuffer cmd)
        {
            var ctx = d.Ctx;
            var cs = m_Cull;
            ctx.SetViewConstants(cmd, cs);
            cmd.SetComputeVectorArrayParam(cs, CullPlanes, d.Planes);
            cmd.SetComputeVectorParam(cs, HzbSize, new Vector4(d.State.HzbWidth, d.State.HzbHeight, d.State.HzbMips, 0));
            cmd.SetComputeIntParam(cs, PostPhase, d.Post ? 1 : 0);
            cmd.SetComputeIntParam(cs, FinalPhase, d.Final ? 1 : 0);
            cmd.SetComputeIntParam(cs, LodFeedback, ctx.Settings.handleListOverflow ? 1 : 0);
            cmd.SetComputeIntParam(cs, BatchCapacity, d.State.Batches.count);
            cmd.SetComputeFloatParam(cs, LodFloor, Mathf.Max(0f, ctx.LodFloorWS));
            cmd.SetComputeIntParam(cs, LodRange, ctx.Settings.lodRangeCulling ? 1 : 0);
            cmd.SetComputeIntParam(cs, Spheres, VGCullingDebug.SkipInstanceSpheres ? 0 : 1);
            cmd.SetComputeVectorArrayParam(cs, ReceiverPlanes, d.ReceiverPlanes);
            cmd.SetComputeVectorParam(cs, ShadowSweep, d.Sweep);
            cmd.SetComputeIntParam(cs, HwChunkTriangles, Mathf.Max(0, ctx.HwChunkTriangles));

            // The args buffer is only bound to kernels that are dispatched directly.
            Bind(cmd, d, m_Reset);
            Bind(cmd, d, m_ResetPost);
            Bind(cmd, d, m_InstanceMain);
            Bind(cmd, d, m_InstancePost);
            Bind(cmd, d, m_ClusterCull);
            Bind(cmd, d, m_OccludedCull);
            Bind(cmd, d, m_PrepareArgs);
            Bind(cmd, d, m_Finalize);
            Bind(cmd, d, m_RewindPost);
            cmd.SetComputeBufferParam(cs, m_PrepareArgs, VGShaderIds.Args, ctx.Args);
            cmd.SetComputeBufferParam(cs, m_Finalize, VGShaderIds.Args, ctx.Args);

            int repeat = Mathf.Max(1, VGCullingDebug.RepeatCount);
            for (int r = 0; r < repeat; r++)
            {
                if (!d.Post)
                {
                    cmd.DispatchCompute(cs, m_Reset, 1, 1, 1);
                    // 2D: a 1D dispatch of (count + 63) / 64 groups passes the 65535 limit at 4,194,240 instances.
                    VGDispatch.Groups2D((ctx.InstanceCount + 63L) / 64, out int gx, out int gy);
                    if (gx > 0) cmd.DispatchCompute(cs, m_InstanceMain, gx, gy, 1);
                }
                else
                {
                    if (r > 0) cmd.DispatchCompute(cs, m_RewindPost, 1, 1, 1);
                    cmd.DispatchCompute(cs, m_ResetPost, 1, 1, 1);
                    cmd.DispatchCompute(cs, m_InstancePost, ctx.Args, ArgsPostInstances);
                }
                cmd.DispatchCompute(cs, m_PrepareArgs, 1, 1, 1);
                cmd.DispatchCompute(cs, m_ClusterCull, ctx.Args, ArgsClusterCull);
                if (d.Post) cmd.DispatchCompute(cs, m_OccludedCull, ctx.Args, ArgsPostClusters);
                cmd.DispatchCompute(cs, m_Finalize, 1, 1, 1);
            }
        }

        void Bind(ComputeCommandBuffer cmd, CullData d, int k)
        {
            var ctx = d.Ctx;
            var cs = m_Cull;
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.Clusters, ctx.Clusters);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.Instances, ctx.Instances);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.MeshInfo, ctx.MeshInfo);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.InstanceSpheres, ctx.InstanceSpheres);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.SwClusters, ctx.SwClusters);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.HwClusters, ctx.HwClusters);
            cmd.SetComputeBufferParam(cs, k, VGShaderIds.Counters, ctx.Counters);
            cmd.SetComputeBufferParam(cs, k, Batches, d.State.Batches);
            cmd.SetComputeBufferParam(cs, k, OccludedInstances, d.State.OccludedInstances);
            cmd.SetComputeBufferParam(cs, k, OccludedClusters, d.State.OccludedClusters);
            cmd.SetComputeTextureParam(cs, k, Hzb, d.Hzb);
        }

        public void RecordBuildHzb(RenderGraph rg, VGFrameContext ctx, VGPhase phase)
        {
            var state = State(ctx);

            using var builder = rg.AddComputePass<HzbData>(phase == VGPhase.Main ? "VG HZB Main" : "VG HZB Post", out var data);
            data.Self = this;
            data.Ctx = ctx;
            data.State = state;
            data.Final = phase == VGPhase.Post;
            data.Hzb = rg.ImportTexture(state.Hzb);

            builder.UseBuffer(ctx.VisBuffer, VGCullingDebug.WriteSyntheticDepth ? AccessFlags.ReadWrite : AccessFlags.Read);
            builder.UseTexture(data.Hzb, AccessFlags.ReadWrite);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (HzbData d, ComputeGraphContext c) => d.Self.ExecuteHzb(d, c.cmd));
        }

        void ExecuteHzb(HzbData d, ComputeCommandBuffer cmd)
        {
            var ctx = d.Ctx;
            var s = d.State;

            if (VGCullingDebug.WriteSyntheticDepth)
            {
                ctx.SetViewConstants(cmd, m_Debug);
                cmd.SetComputeFloatParam(m_Debug, WallDepth, VGCullingDebug.WallDeviceDepth);
                cmd.SetComputeBufferParam(m_Debug, 0, VGShaderIds.VisBuffer, ctx.VisBuffer);
                cmd.DispatchCompute(m_Debug, 0, (ctx.Width + 7) / 8, (ctx.Height + 7) / 8, 1);
            }

            ctx.SetViewConstants(cmd, m_Hzb);
            for (int r = 0; r < Mathf.Max(1, VGCullingDebug.RepeatCount); r++)
            {
                int w = s.HzbWidth, h = s.HzbHeight;
                cmd.SetComputeVectorParam(m_Hzb, HzbMipSize, new Vector4(w, h, ctx.Width, ctx.Height));
                cmd.SetComputeBufferParam(m_Hzb, 0, VGShaderIds.VisBuffer, ctx.VisBuffer);
                cmd.SetComputeTextureParam(m_Hzb, 0, HzbDst, d.Hzb, 0);
                cmd.DispatchCompute(m_Hzb, 0, (w + 7) / 8, (h + 7) / 8, 1);
                for (int mip = 1; mip < s.HzbMips; mip++)
                {
                    int sw = w, sh = h;
                    w = Mathf.Max(1, w >> 1); h = Mathf.Max(1, h >> 1);
                    cmd.SetComputeVectorParam(m_Hzb, HzbMipSize, new Vector4(w, h, sw, sh));
                    cmd.SetComputeTextureParam(m_Hzb, 1, HzbSrc, d.Hzb, mip - 1);
                    cmd.SetComputeTextureParam(m_Hzb, 1, HzbDst, d.Hzb, mip);
                    cmd.DispatchCompute(m_Hzb, 1, (w + 7) / 8, (h + 7) / 8, 1);
                }
            }

            // Set at execution time: the cull passes of this frame must still see the old value.
            if (d.Final) ctx.View.HistoryValid = true;
        }

        public void Dispose() { } // per-view resources are owned by VGViewResources.CullingState
    }
}
