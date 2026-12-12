// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: records the per-page draw command dispatches and the windowed
// depth draws into a command buffer.
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Shadows.Casters
{
    /// <summary>One indirect draw: a submesh drawn once per (instance, view, raster window).</summary>
    public struct AgesVsmMeshDraw
    {
        public Mesh Mesh;
        public int SubMesh;
    }

    /// <summary>The GPU half of the mesh casters.</summary>
    public sealed class AgesVsmMeshRasterizer : IDisposable
    {
        public const int ArgsWords = 5;
        const int StatWords = 32;
        const int WindowTexels = AgesVsmConstants.RasterWindowPages * AgesVsmConstants.PageSize;

        /// <summary>Everything one raster reads and writes.</summary>
        public struct Inputs
        {
            public IReadOnlyList<AgesVsmMeshDraw> Draws;
            public GraphicsBuffer DrawItems;            // uint2: instance index, draw index
            public int DrawItemCount;
            public GraphicsBuffer RasterViews;
            public int ViewCount;
            public GraphicsBuffer Instances;            // AgesVsmGpuInstance, all backends
            public GraphicsBuffer DynamicPrimitives;
            public GraphicsBuffer Constants;
            public GraphicsBuffer UncachedPageRects;
            public RenderTargetIdentifier Pool, PageTable, PageFlags;
            public bool UseReceiverMask;
            public RenderTargetIdentifier ReceiverMask;
            public bool StaticSeparate;
            /// <summary>Cull against this frame's per-page HZB; needs Hzb and AllocatedPageRects.</summary>
            public bool UseHzb;
            public RenderTargetIdentifier Hzb;
            public GraphicsBuffer AllocatedPageRects;
        }

        static readonly int DrawItemsId = Shader.PropertyToID("_AgesVsmDrawItems");
        static readonly int ViewCountId = Shader.PropertyToID("_AgesVsmViewCount");
        static readonly int DrawItemCountId = Shader.PropertyToID("_AgesVsmDrawItemCount");
        static readonly int DrawCountId = Shader.PropertyToID("_AgesVsmDrawCount");
        static readonly int VisibleCapacityId = Shader.PropertyToID("_AgesVsmVisibleCapacity");
        static readonly int StaticSeparateId = Shader.PropertyToID("_AgesVsmStaticSeparate");
        static readonly int VisibleInstancesId = Shader.PropertyToID("_AgesVsmVisibleInstances");
        static readonly int VisibleCountId = Shader.PropertyToID("_AgesVsmVisibleCount");
        static readonly int DrawArgsId = Shader.PropertyToID("_AgesVsmDrawArgs");
        static readonly int InstanceIdOffsetsId = Shader.PropertyToID("_AgesVsmInstanceIdOffsets");
        static readonly int TmpOffsetsId = Shader.PropertyToID("_AgesVsmTmpInstanceIdOffsets");
        static readonly int InstanceIdsId = Shader.PropertyToID("_AgesVsmInstanceIds");
        static readonly int PageInfosId = Shader.PropertyToID("_AgesVsmPageInfos");
        static readonly int MeshStatsId = Shader.PropertyToID("_AgesVsmMeshStats");
        static readonly int DispatchArgsId = Shader.PropertyToID("_AgesVsmDispatchArgs");
        static readonly int DrawIndexId = Shader.PropertyToID("_AgesVsmDrawIndex");

        readonly ComputeShader m_Cull;
        readonly Material m_Material;
        readonly RenderTexture m_Dummy;
        readonly int m_Clear, m_CullKernel, m_Allocate, m_WriteArgs, m_Output;
        readonly int m_Capacity;
        readonly GraphicsBuffer m_Visible, m_InstanceIds, m_PageInfos, m_DispatchArgs;
        GraphicsBuffer m_Offsets, m_TmpOffsets;
        uint[] m_ArgsData = Array.Empty<uint>();

        /// <summary>Indirect draw arguments of the last record, 5 words per draw.</summary>
        public GraphicsBuffer DrawArgs { get; private set; }
        /// <summary>Word 0: visible (instance, view, window) commands of the last record.</summary>
        public GraphicsBuffer VisibleCount { get; }
        /// <summary>AGES_VSM_STAT_* words (the mesh instance counts).</summary>
        public GraphicsBuffer Stats { get; }
        public int Capacity => m_Capacity;

        public AgesVsmMeshRasterizer(ComputeShader cull, Shader depth, int capacity = 1 << 18)
        {
            m_Cull = cull != null ? cull : throw new ArgumentNullException(nameof(cull));
            m_Material = new Material(depth != null ? depth : throw new ArgumentNullException(nameof(depth)))
            { enableInstancing = true, hideFlags = HideFlags.HideAndDontSave };
            m_Dummy = new RenderTexture(WindowTexels, WindowTexels, 0, RenderTextureFormat.R8)
            { name = "AgesVsm RasterWindow", hideFlags = HideFlags.HideAndDontSave };
            m_Dummy.Create();
            m_Clear = cull.FindKernel("ClearPerPageDrawCommandsCs");
            m_CullKernel = cull.FindKernel("CullPerPageDrawCommandsCs");
            m_Allocate = cull.FindKernel("AllocateCommandInstanceOutputSpaceCs");
            m_WriteArgs = cull.FindKernel("WriteOutputDispatchArgsCs");
            m_Output = cull.FindKernel("OutputCommandInstanceListsCs");
            m_Capacity = capacity;
            m_Visible = Structured(capacity, 16, "AgesVsm VisibleInstances");
            m_InstanceIds = Structured(capacity, 4, "AgesVsm InstanceIds");
            m_PageInfos = Structured(capacity, 4, "AgesVsm PageInfos");
            VisibleCount = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 2, 4) { name = "AgesVsm VisibleCount" };
            Stats = new GraphicsBuffer(GraphicsBuffer.Target.Raw, StatWords, 4) { name = "AgesVsm MeshStats" };
            m_DispatchArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw, 3, 4)
            { name = "AgesVsm OutputArgs" };
        }

        static GraphicsBuffer Structured(int count, int stride, string name) =>
            new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, stride) { name = name };

        public static bool IsSupported(ComputeShader cull, Shader depth)
        {
            if (cull == null || depth == null || !depth.isSupported || !SystemInfo.supportsComputeShaders ||
                !SystemInfo.supportsInstancing || !SystemInfo.supportsIndirectArgumentsBuffer)
                return false;
            foreach (var name in new[] { "ClearPerPageDrawCommandsCs", "CullPerPageDrawCommandsCs",
                                         "AllocateCommandInstanceOutputSpaceCs", "WriteOutputDispatchArgsCs",
                                         "OutputCommandInstanceListsCs" })
                if (!cull.HasKernel(name) || !cull.IsSupported(cull.FindKernel(name)))
                    return false;
            return true;
        }

        void EnsureDraws(int count)
        {
            if (DrawArgs != null && DrawArgs.count >= count * ArgsWords)
                return;
            int size = Mathf.NextPowerOfTwo(Mathf.Max(count, 16));
            DrawArgs?.Dispose();
            m_Offsets?.Dispose();
            m_TmpOffsets?.Dispose();
            DrawArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw,
                                          size * ArgsWords, 4) { name = "AgesVsm DrawArgs" };
            m_Offsets = Structured(size, 4, "AgesVsm InstanceIdOffsets");
            m_TmpOffsets = Structured(size, 4, "AgesVsm TmpInstanceIdOffsets");
        }

        public void Record(CommandBuffer cmd, in Inputs i)
        {
            int draws = i.Draws.Count;
            if (draws == 0 || i.DrawItemCount == 0 || i.ViewCount == 0)
                return;
            EnsureDraws(draws);

            // Index ranges from the CPU; the GPU counts the instances.
            if (m_ArgsData.Length != DrawArgs.count)
                m_ArgsData = new uint[DrawArgs.count];
            Array.Clear(m_ArgsData, 0, m_ArgsData.Length);
            for (int d = 0; d < draws; d++)
            {
                var draw = i.Draws[d];
                m_ArgsData[d * ArgsWords] = draw.Mesh.GetIndexCount(draw.SubMesh);
                m_ArgsData[d * ArgsWords + 2] = draw.Mesh.GetIndexStart(draw.SubMesh);
                m_ArgsData[d * ArgsWords + 3] = draw.Mesh.GetBaseVertex(draw.SubMesh);
            }
            cmd.SetBufferData(DrawArgs, m_ArgsData);

            var cs = m_Cull;
            cmd.SetComputeIntParam(cs, ViewCountId, i.ViewCount);
            cmd.SetComputeIntParam(cs, DrawItemCountId, i.DrawItemCount);
            cmd.SetComputeIntParam(cs, DrawCountId, draws);
            cmd.SetComputeIntParam(cs, VisibleCapacityId, m_Capacity);
            cmd.SetComputeIntParam(cs, StaticSeparateId, i.StaticSeparate ? 1 : 0);
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, i.Constants, 0,
                                              AgesVsmConstants.FrameConstantWords * 4);

            cmd.SetComputeBufferParam(cs, m_Clear, VisibleCountId, VisibleCount);
            cmd.SetComputeBufferParam(cs, m_Clear, MeshStatsId, Stats);
            cmd.DispatchCompute(cs, m_Clear, 1, 1, 1);

            int k = m_CullKernel;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_VSM_HZB"), i.UseHzb);
            if (i.UseHzb)
            {
                cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.Hzb, i.Hzb);
                cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageTable, i.PageTable);
                cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.AllocatedPageRects, i.AllocatedPageRects);
            }
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_VSM_RECEIVER_MASK"), i.UseReceiverMask);
            if (i.UseReceiverMask) cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.ReceiverMask, i.ReceiverMask);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.RasterViews, i.RasterViews);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Instances, i.Instances);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.DynamicPrimitives, i.DynamicPrimitives);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.UncachedPageRects, i.UncachedPageRects);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageFlags, i.PageFlags);
            cmd.SetComputeBufferParam(cs, k, DrawItemsId, i.DrawItems);
            cmd.SetComputeBufferParam(cs, k, VisibleInstancesId, m_Visible);
            cmd.SetComputeBufferParam(cs, k, VisibleCountId, VisibleCount);
            cmd.SetComputeBufferParam(cs, k, DrawArgsId, DrawArgs);
            cmd.SetComputeBufferParam(cs, k, MeshStatsId, Stats);
            cmd.DispatchCompute(cs, k, (i.DrawItemCount + 63) / 64, 1, 1);

            k = m_Allocate;
            cmd.SetComputeBufferParam(cs, k, DrawArgsId, DrawArgs);
            cmd.SetComputeBufferParam(cs, k, VisibleCountId, VisibleCount);
            cmd.SetComputeBufferParam(cs, k, InstanceIdOffsetsId, m_Offsets);
            cmd.SetComputeBufferParam(cs, k, TmpOffsetsId, m_TmpOffsets);
            cmd.DispatchCompute(cs, k, (draws + 63) / 64, 1, 1);

            k = m_WriteArgs;
            cmd.SetComputeBufferParam(cs, k, VisibleCountId, VisibleCount);
            cmd.SetComputeBufferParam(cs, k, DispatchArgsId, m_DispatchArgs);
            cmd.DispatchCompute(cs, k, 1, 1, 1);

            k = m_Output;
            cmd.SetComputeBufferParam(cs, k, VisibleCountId, VisibleCount);
            cmd.SetComputeBufferParam(cs, k, VisibleInstancesId, m_Visible);
            cmd.SetComputeBufferParam(cs, k, TmpOffsetsId, m_TmpOffsets);
            cmd.SetComputeBufferParam(cs, k, InstanceIdsId, m_InstanceIds);
            cmd.SetComputeBufferParam(cs, k, PageInfosId, m_PageInfos);
            cmd.DispatchCompute(cs, k, m_DispatchArgs, 0);

            cmd.SetRenderTarget(m_Dummy);
            cmd.SetViewport(new Rect(0, 0, WindowTexels, WindowTexels));
            cmd.SetRandomWriteTarget(1, i.Pool);
            cmd.SetGlobalConstantBuffer(i.Constants, AgesVsmShaderIds.Constants, 0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetGlobalTexture(AgesVsmShaderIds.PageTable, i.PageTable);
            cmd.SetGlobalTexture(AgesVsmShaderIds.PageFlags, i.PageFlags);
            cmd.SetGlobalBuffer(AgesVsmShaderIds.UncachedPageRects, i.UncachedPageRects);
            cmd.SetGlobalBuffer(AgesVsmShaderIds.RasterViews, i.RasterViews);
            cmd.SetGlobalBuffer(AgesVsmShaderIds.Instances, i.Instances);
            cmd.SetGlobalBuffer(InstanceIdOffsetsId, m_Offsets);
            cmd.SetGlobalBuffer(InstanceIdsId, m_InstanceIds);
            cmd.SetGlobalBuffer(PageInfosId, m_PageInfos);
            for (int d = 0; d < draws; d++)
            {
                cmd.SetGlobalInt(DrawIndexId, d);
                cmd.DrawMeshInstancedIndirect(i.Draws[d].Mesh, i.Draws[d].SubMesh, m_Material, 0, DrawArgs,
                                              d * ArgsWords * 4);
            }
            cmd.ClearRandomWriteTargets();
        }

        public void Dispose()
        {
            m_Visible.Dispose();
            m_InstanceIds.Dispose();
            m_PageInfos.Dispose();
            m_DispatchArgs.Dispose();
            VisibleCount.Dispose();
            Stats.Dispose();
            DrawArgs?.Dispose();
            m_Offsets?.Dispose();
            m_TmpOffsets?.Dispose();
            m_Dummy.Release();
            CoreUtils.Destroy(m_Dummy);
            CoreUtils.Destroy(m_Material);
        }
    }
}
