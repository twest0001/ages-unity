// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. The virtual shadow map page pipeline: owns the persistent GPU
// resources and records the kernels into RenderGraph (stages in
// AgesVsmPageStages.cs).
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows.Gpu
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed partial class AgesVsmPagePipeline : IAgesVsmPagePipeline, IAgesVsmPagePipelineExtensions
    {
        readonly AgesVsmKernels m_Kernels;
        readonly Action<AsyncGPUReadbackRequest> m_OnFeedback;
        AgesVsmGpuResources m_Resources;
        readonly RTHandle[] m_PageFlagHandles = new RTHandle[2];
        readonly RTHandle[] m_ReceiverMaskHandles = new RTHandle[2];
        RTHandle m_PoolHandle, m_PageTableHandle, m_HzbHandle;

        int m_Current;                  // which of the double buffers this frame writes
        bool m_SetupRecorded;           // page setup ran for the frame in m_Current
        bool m_HasCacheData;            // the previous frame's pages can be reused
        bool m_ClearMetadata;

        // This frame's data, staged until the passes execute.
        AgesVsmStaging<uint> m_Constants, m_ProjectionIds, m_Records, m_DynamicBits, m_BinnedIds, m_DirectionalIds, m_LocalIds;
        AgesVsmStaging<AgesVsmNextData> m_NextData;
        AgesVsmStaging<AgesVsmRasterView> m_RasterViews;
        AgesVsmStaging<Vector4> m_ViewRows;
        readonly AgesVsmStaging<AgesVsmInvalidationItem>[] m_Items = new AgesVsmStaging<AgesVsmInvalidationItem>[2];
        readonly int[] m_BinSizes = new int[BinCount];
        int m_RasterViewCount, m_MapCount;
        int m_ViewWidth, m_ViewHeight;
        AgesVsmViewData.Settings m_ViewSettings = AgesVsmViewData.Settings.Default;

        AgesVsmGpuFeedback m_Feedback;
        bool m_HasFeedback;

        public AgesVsmPagePipeline()
        {
            m_OnFeedback = OnFeedback;
            if (SystemInfo.supportsComputeShaders &&
                SystemInfo.IsFormatSupported(GraphicsFormat.R32_UInt, GraphicsFormatUsage.LoadStore))
                m_Kernels = AgesVsmKernels.Load();
        }

        public bool IsSupported => m_Kernels != null;

        internal AgesVsmGpuResources Resources => m_Resources;
        internal AgesVsmKernels Kernels => m_Kernels;
        internal int CurrentIndex => m_Current;
        internal bool HasCacheData => m_HasCacheData;

        public bool EnsureResources(in AgesVsmResourceDesc desc)
        {
            if (!IsSupported || desc.gpu_format != AgesVsmConstants.GpuFormat) return false;
            if (m_Resources == null || m_Resources.Desc.generation != desc.generation)
            {
                ReleaseResources();
                try
                {
                    m_Resources = new AgesVsmGpuResources(desc);
                }
                catch (Exception e)
                {
                    Debug.LogError("AGES virtual shadow maps: " + e.Message);
                    ReleaseResources();
                    return false;
                }
                m_Current = 0;
                m_SetupRecorded = false;
                m_ClearMetadata = true;
            }
            if ((desc.flags & AgesVsmH.AGES_VSM_RES_DROP_GPU_CACHE) != 0) m_ClearMetadata = true;
            return true;
        }

        // ---- CPU side of a frame ----------------------------------------------
        internal unsafe void PrepareFrame(AgesVsmFrameContext ctx, in AgesVsmFrameUpload upload)
        {
            // Swap only past a frame whose pages were built; a frame without page
            // setup leaves ids that the next data cannot be applied to.
            bool previousBuilt = m_SetupRecorded;
            if (previousBuilt) m_Current ^= 1;
            m_SetupRecorded = false;
            m_HasCacheData = upload.PrevGpuDataValid && previousBuilt && !m_ClearMetadata;

            var r = m_Resources;

            m_Constants.Resize(AgesVsmConstants.FrameConstantWords);
            NativeArray<uint> constants = m_Constants.Data;
            for (int i = 0; i < AgesVsmConstants.FrameConstantWords; i++)
                constants[i] = i < upload.Constants.Length ? upload.Constants[i] : 0u;
            m_MapCount = (int)(constants[0] + constants[1]);

            m_ProjectionIds.CopyFrom(upload.ProjectionIds);
            int words = AgesVsmConstants.ProjectionRecordSize / 4;
            m_Records.Resize(m_ProjectionIds.Length * words);
            if (m_ProjectionIds.Length > 0)
                UnsafeUtility.MemCpy(m_Records.Data.GetUnsafePtr(), upload.ProjectionRecords.GetUnsafeReadOnlyPtr(),
                                     (long)m_ProjectionIds.Length * AgesVsmConstants.ProjectionRecordSize);
            BuildMapLists();

            m_NextData.CopyFrom(upload.NextData);
            AgesVsmGpuResources.EnsureCapacity(ref r.NextData, m_NextData.Length, 16);

            m_DynamicBits.CopyFrom(upload.DynamicPrimitiveBits);
            m_DynamicBits.Length = Mathf.Min(m_DynamicBits.Length, r.DynamicPrimitives.count);

            m_RasterViewCount = ctx.RasterViews != null ? Mathf.Min(ctx.RasterViewCount, ctx.RasterViews.Length) : 0;
            m_RasterViews.Resize(m_RasterViewCount);
            for (int i = 0; i < m_RasterViewCount; i++)
            {
                NativeArray<AgesVsmRasterView> views = m_RasterViews.Data;
                views[i] = ctx.RasterViews[i];
            }
            AgesVsmGpuResources.EnsureCapacity(ref r.RasterViews, m_RasterViewCount, UnsafeUtility.SizeOf<AgesVsmRasterView>());

            m_Items[0].Length = 0;
            m_Items[1].Length = 0;

            PrepareFilterable();
        }

        internal bool PrepareInvalidation(int phase, NativeArray<AgesVsmInvalidationItem> items)
        {
            if (!m_HasCacheData || phase < 0 || phase > 1 || !items.IsCreated || items.Length == 0) return false;
            m_Items[phase].CopyFrom(items);
            AgesVsmGpuResources.EnsureCapacity(ref m_Resources.InvalidationItems[phase], items.Length, 16);
            return true;
        }

        internal void PrepareView(AgesVsmViewData view, bool hasNormals)
        {
            m_ViewWidth = view.Width;
            m_ViewHeight = view.Height;
            var settings = AgesVsmViewData.Settings.Default;
            settings.DirectionalLightCount = m_DirectionalIds.Length;
            settings.LocalLightCount = m_LocalIds.Length;
            settings.CullBackfacingPixels = hasNormals;
            m_ViewSettings = settings;
            m_ViewRows.Resize(AgesVsmViewData.RowCount);
            view.Write(m_ViewRows.Data.GetSubArray(0, AgesVsmViewData.RowCount), settings);
        }

        internal void MarkSetupRecorded() => m_SetupRecorded = true;

        // ---- RenderGraph --------------------------------------------------------
        enum PassKind { Upload, Invalidate, PageSetup, OccluderHzb, PostRaster, Projection, DebugView, ProjectionLocal }

        sealed class PassData
        {
            public AgesVsmPagePipeline Pipeline;
            public PassKind Kind;
            public TextureHandle Depth, Normals, Output;
            public BufferHandle Instances;
            public int Phase, VsmId;
            public AgesVsmDebugView View;
        }

        static readonly BaseRenderFunc<PassData, UnsafeGraphContext> s_Execute = Execute;

        static void Execute(PassData d, UnsafeGraphContext context)
        {
            CommandBuffer cmd = CommandBufferHelpers.GetNativeCommandBuffer(context.cmd);
            AgesVsmPagePipeline p = d.Pipeline;
            switch (d.Kind)
            {
                case PassKind.Upload:
                    p.StageUpload(cmd);
                    break;
                case PassKind.Invalidate:
                    p.StageInvalidate(cmd, d.Phase, (GraphicsBuffer)d.Instances);
                    break;
                case PassKind.PageSetup:
                    bool setupNormals = d.Normals.IsValid();
                    p.StagePageSetup(cmd, d.Depth, setupNormals ? d.Normals : default(RenderTargetIdentifier), setupNormals);
                    break;
                case PassKind.OccluderHzb:
                    p.StageHzb(cmd, countStats: false);
                    break;
                case PassKind.ProjectionLocal:
                    // Without lights the pass has no textures: it only clears the global count.
                    bool localNormals = d.Normals.IsValid(), hasTargets = d.Output.IsValid();
                    p.StageProjectLocal(cmd, hasTargets ? d.Depth : default(RenderTargetIdentifier),
                        localNormals ? d.Normals : default(RenderTargetIdentifier), localNormals,
                        hasTargets ? d.Output : default(RenderTargetIdentifier));
                    break;
                case PassKind.DebugView:
                    p.StageDebugView(cmd, d.VsmId, d.View, d.Depth, d.Output);
                    break;
                case PassKind.PostRaster:
                    p.StagePostRaster(cmd);
                    break;
                case PassKind.Projection:
                    bool normals = d.Normals.IsValid();
                    p.StageProjectDirectional(cmd, d.VsmId, d.Depth,
                        normals ? d.Normals : default(RenderTargetIdentifier), normals, d.Output);
                    break;
            }
        }

        IUnsafeRenderGraphBuilder AddPass(RenderGraph rg, string name, PassKind kind, out PassData data)
        {
            var builder = rg.AddUnsafePass(name, out data);
            data.Pipeline = this;
            data.Kind = kind;
            data.Depth = data.Normals = data.Output = TextureHandle.nullHandle;
            data.Instances = default;
            data.Phase = data.VsmId = 0;
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(s_Execute);
            return builder;
        }

        static void UseShared(IUnsafeRenderGraphBuilder builder, AgesVsmFrameContext ctx, AccessFlags access)
        {
            builder.UseTexture(ctx.PhysicalPool, access);
            builder.UseTexture(ctx.PageTable, access);
            builder.UseTexture(ctx.PageFlags, access);
            if (ctx.ReceiverMask.IsValid()) builder.UseTexture(ctx.ReceiverMask, access);
            builder.UseBuffer(ctx.Constants, access);
            builder.UseBuffer(ctx.Projection, access);
            builder.UseBuffer(ctx.RasterViewBuffer, access);
            builder.UseBuffer(ctx.DynamicPrimitives, access);
            builder.UseBuffer(ctx.UncachedPageRects, access);
            builder.UseBuffer(ctx.AllocatedPageRects, access);
        }

        public void BeginFrame(RenderGraph rg, AgesVsmFrameContext ctx, in AgesVsmFrameUpload upload)
        {
            if (m_Resources == null) return;
            PrepareFrame(ctx, upload);
            var r = m_Resources;
            m_PoolHandle ??= RTHandles.Alloc(r.PhysicalPool);
            m_PageTableHandle ??= RTHandles.Alloc(r.PageTable);
            for (int i = 0; i < 2; i++) m_PageFlagHandles[i] ??= RTHandles.Alloc(r.PageFlags[i]);

            if (upload.Instances != null) ctx.Instances = rg.ImportBuffer(upload.Instances);
            ctx.PhysicalPool = rg.ImportTexture(m_PoolHandle);
            ctx.PageTable = rg.ImportTexture(m_PageTableHandle);
            ctx.PageFlags = rg.ImportTexture(m_PageFlagHandles[m_Current]);
            if (r.ReceiverMask[0] != null)
                for (int i = 0; i < 2; i++) m_ReceiverMaskHandles[i] ??= RTHandles.Alloc(r.ReceiverMask[i]);
            ctx.ReceiverMask = r.ReceiverMask[0] != null ? rg.ImportTexture(m_ReceiverMaskHandles[m_Current])
                                                         : TextureHandle.nullHandle;
            ctx.Constants = rg.ImportBuffer(r.Constants[m_Current]);
            ctx.Projection = rg.ImportBuffer(r.Projection[m_Current]);
            ctx.RasterViewBuffer = rg.ImportBuffer(r.RasterViews);
            ctx.DynamicPrimitives = rg.ImportBuffer(r.DynamicPrimitives);
            ctx.UncachedPageRects = rg.ImportBuffer(r.UncachedPageRects);
            ctx.AllocatedPageRects = rg.ImportBuffer(r.AllocatedPageRects[m_Current]);
            if (r.Hzb != null) m_HzbHandle ??= RTHandles.Alloc(r.Hzb);
            ctx.Hzb = r.Hzb != null ? rg.ImportTexture(m_HzbHandle) : TextureHandle.nullHandle;
            ctx.HzbValid = false;    // until RecordOccluderHzb: older contents must not cull

            using var builder = AddPass(rg, "AGES VSM upload", PassKind.Upload, out _);
            UseShared(builder, ctx, AccessFlags.Write);
        }

        public void RecordInvalidation(RenderGraph rg, AgesVsmFrameContext ctx, int phase, NativeArray<AgesVsmInvalidationItem> items)
        {
            if (m_Resources == null || !ctx.Instances.IsValid() || !PrepareInvalidation(phase, items)) return;
            using var builder = AddPass(rg, phase == 0 ? "AGES VSM invalidation (old)" : "AGES VSM invalidation (new)",
                                        PassKind.Invalidate, out PassData data);
            data.Phase = phase;
            data.Instances = ctx.Instances;
            builder.UseBuffer(ctx.Instances, AccessFlags.Read);
            builder.UseBuffer(ctx.DynamicPrimitives, AccessFlags.Read);
        }

        public void RecordPageSetup(RenderGraph rg, AgesVsmFrameContext ctx, TextureHandle cameraDepth, TextureHandle cameraNormals)
        {
            if (m_Resources == null || !cameraDepth.IsValid()) return;
            RenderTargetInfo info = rg.GetRenderTargetInfo(cameraDepth);
            PrepareView(AgesVsmViewData.From(ctx, info.width, info.height), cameraNormals.IsValid());
            MarkSetupRecorded();

            using var builder = AddPass(rg, "AGES VSM page setup", PassKind.PageSetup, out PassData data);
            data.Depth = cameraDepth;
            data.Normals = cameraNormals;
            builder.UseTexture(cameraDepth, AccessFlags.Read);
            if (cameraNormals.IsValid()) builder.UseTexture(cameraNormals, AccessFlags.Read);
            UseShared(builder, ctx, AccessFlags.ReadWrite);
        }

        public void RecordPostRaster(RenderGraph rg, AgesVsmFrameContext ctx)
        {
            if (m_Resources == null) return;
            using var builder = AddPass(rg, "AGES VSM post raster", PassKind.PostRaster, out _);
            UseShared(builder, ctx, AccessFlags.ReadWrite);
            if (ctx.Hzb.IsValid()) builder.UseTexture(ctx.Hzb, AccessFlags.ReadWrite);
        }

        public void RecordOccluderHzb(RenderGraph rg, AgesVsmFrameContext ctx)
        {
            if (m_Resources?.Hzb == null || !m_SetupRecorded || !ctx.Hzb.IsValid()) return;
            using var builder = AddPass(rg, "AGES VSM occluder HZB", PassKind.OccluderHzb, out _);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.Read);
            builder.UseTexture(ctx.Hzb, AccessFlags.ReadWrite);
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            ctx.HzbValid = true;
        }

        public void RecordProjectionDirectional(RenderGraph rg, AgesVsmFrameContext ctx, int vsmId,
                                                TextureHandle cameraDepth, TextureHandle cameraNormals, TextureHandle output)
        {
            if (m_Resources == null || !cameraDepth.IsValid() || !output.IsValid() || m_ViewWidth == 0) return;
            using var builder = AddPass(rg, "AGES VSM projection", PassKind.Projection, out PassData data);
            data.VsmId = vsmId;
            data.Depth = cameraDepth;
            data.Normals = cameraNormals;
            data.Output = output;
            builder.UseTexture(cameraDepth, AccessFlags.Read);
            if (cameraNormals.IsValid()) builder.UseTexture(cameraNormals, AccessFlags.Read);
            builder.UseTexture(output, AccessFlags.Write);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.Read);
            builder.UseTexture(ctx.PageTable, AccessFlags.Read);
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            builder.UseBuffer(ctx.Projection, AccessFlags.Read);
            builder.AllowGlobalStateModification(true);      // the globals custom shaders read
        }

        public void RecordProjectionLocal(RenderGraph rg, AgesVsmFrameContext ctx, ReadOnlySpan<AgesVsmLocalLight> lights,
                                          TextureHandle cameraDepth, TextureHandle cameraNormals, TextureHandle output)
        {
            if (m_Resources == null || m_ViewWidth == 0) return;
            bool project = lights.Length > 0 && cameraDepth.IsValid() && output.IsValid();
            PrepareLocalLights(project ? lights : default);
            using var builder = AddPass(rg, "AGES VSM local projection", PassKind.ProjectionLocal, out PassData data);
            builder.AllowGlobalStateModification(true);
            if (!project) return;
            data.Depth = cameraDepth;
            data.Normals = cameraNormals;
            data.Output = output;
            builder.UseTexture(cameraDepth, AccessFlags.Read);
            if (cameraNormals.IsValid()) builder.UseTexture(cameraNormals, AccessFlags.Read);
            builder.UseTexture(output, AccessFlags.Write);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.Read);
            builder.UseTexture(ctx.PageTable, AccessFlags.Read);
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            builder.UseBuffer(ctx.Projection, AccessFlags.Read);
            builder.SetGlobalTextureAfterPass(output, AgesVsmIds.LocalShadowMask);
        }

        public void RecordDebugView(RenderGraph rg, AgesVsmFrameContext ctx, int vsmId, AgesVsmDebugView view,
                                    TextureHandle cameraDepth, TextureHandle output)
        {
            if (m_Resources == null || !cameraDepth.IsValid() || !output.IsValid() || m_ViewWidth == 0) return;
            using var builder = AddPass(rg, "AGES VSM debug view", PassKind.DebugView, out PassData data);
            data.VsmId = vsmId;
            data.View = view;
            data.Depth = cameraDepth;
            data.Output = output;
            builder.UseTexture(cameraDepth, AccessFlags.Read);
            builder.UseTexture(output, AccessFlags.Write);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.Read);
            builder.UseTexture(ctx.PageTable, AccessFlags.Read);
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            builder.UseBuffer(ctx.Projection, AccessFlags.Read);
            builder.UseBuffer(ctx.AllocatedPageRects, AccessFlags.Read);
        }

        public bool TryGetFeedback(out AgesVsmGpuFeedback feedback)
        {
            feedback = m_Feedback;
            bool has = m_HasFeedback;
            m_HasFeedback = false;
            return has;
        }

        void ReleaseResources()
        {
            if (m_Resources == null) return;
            // Pending readbacks refer to the buffers about to go.
            AsyncGPUReadback.WaitAllRequests();
            ReleaseFilterable();
            m_PoolHandle?.Release();
            m_PageTableHandle?.Release();
            m_HzbHandle?.Release();
            m_PoolHandle = m_PageTableHandle = m_HzbHandle = null;
            for (int i = 0; i < 2; i++)
            {
                m_PageFlagHandles[i]?.Release();
                m_PageFlagHandles[i] = null;
                m_ReceiverMaskHandles[i]?.Release();
                m_ReceiverMaskHandles[i] = null;
            }
            m_Resources.Dispose();
            m_Resources = null;
        }

        public void Dispose()
        {
            ReleaseResources();
            m_Constants.Dispose();
            m_ProjectionIds.Dispose();
            m_Records.Dispose();
            m_DynamicBits.Dispose();
            m_BinnedIds.Dispose();
            m_DirectionalIds.Dispose();
            m_LocalIds.Dispose();
            m_NextData.Dispose();
            m_RasterViews.Dispose();
            m_ViewRows.Dispose();
            m_Items[0].Dispose();
            m_Items[1].Dispose();
        }
    }
}
