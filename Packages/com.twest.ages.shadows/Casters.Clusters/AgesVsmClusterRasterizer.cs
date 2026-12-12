// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: records the cluster cull and raster dispatches of
// AgesVsmClusterRaster.hlsl into a command buffer.
using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Shadows.Casters.Clusters
{
    /// <summary>
    /// The GPU half of the cluster casters: owns the work queues and records one
    /// raster of every view. The caster backend feeds it from the frame context;
    /// the tests feed it their own buffers, with either the real page access or
    /// the identity stub compiled into <see cref="Shader"/>.
    /// </summary>
    public sealed class AgesVsmClusterRasterizer : IDisposable
    {
        // Counter words (AGES_VSM_CL_CNT_*).
        public const int CounterChunks = 0;
        public const int CounterPairs = 1;
        public const int CounterTiles = 2;
        public const int CounterTriangles = 3;
        public const int CounterDroppedChunks = 4;
        public const int CounterDroppedPairs = 5;
        public const int CounterDroppedTiles = 6;
        public const int CounterInstances = 7;
        public const int CounterDroppedGuard = 8;
        public const int CounterClustersCulled = 9;
        public const int CounterWords = 16;

        /// <summary>Everything one raster reads and writes.</summary>
        public struct Inputs
        {
            public GraphicsBuffer Clusters, Vertices, Triangles, VgInstances; // VG's scene buffers
            public GraphicsBuffer Materials;            // VG's materials (alpha clip); null = VGScene.MaterialBuffer
            public Texture BaseMaps;                    // VG's base maps (alpha clip); null = VGGpuRaster.BaseMapsOrWhite
            public GraphicsBuffer RasterViews;          // AgesVsmRasterView[ViewCount]
            public GraphicsBuffer ClusterInstances;     // uint2 per VG instance: primitive index, 1 = casts
            public GraphicsBuffer DynamicPrimitives;    // bitset by primitive index
            public GraphicsBuffer Constants;            // null with the stub
            public GraphicsBuffer UncachedPageRects;    // null with the stub
            public RenderTargetIdentifier Pool;         // R32_UInt 2D array
            public RenderTargetIdentifier PageTable;    // ignored when Constants is null
            public RenderTargetIdentifier PageFlags;    // ignored when Constants is null
            public int ViewCount;
            public int InstanceCount;                   // VG instances
            public bool StaticSeparate;
            public float LodThresholdTexels;
        }

        static readonly int ViewCountId = UnityEngine.Shader.PropertyToID("_AgesVsmViewCount");
        static readonly int InstanceCountId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterInstanceCount");
        static readonly int ChunkCapacityId = UnityEngine.Shader.PropertyToID("_AgesVsmChunkCapacity");
        static readonly int PairCapacityId = UnityEngine.Shader.PropertyToID("_AgesVsmPairCapacity");
        static readonly int TileCapacityId = UnityEngine.Shader.PropertyToID("_AgesVsmTileCapacity");
        static readonly int StaticSeparateId = UnityEngine.Shader.PropertyToID("_AgesVsmStaticSeparate");
        static readonly int ArgsStageId = UnityEngine.Shader.PropertyToID("_AgesVsmArgsStage");
        static readonly int LodThresholdId = UnityEngine.Shader.PropertyToID("_AgesVsmLodThreshold");
        static readonly int ClusterInstancesId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterInstances");
        static readonly int ChunksId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterChunks");
        static readonly int PairsId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterPairs");
        static readonly int TilesId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterTiles");
        static readonly int CountersId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterCounters");
        static readonly int ArgsId = UnityEngine.Shader.PropertyToID("_AgesVsmClusterArgs");
        static readonly int BaseMapsId = UnityEngine.Shader.PropertyToID("_VGBaseMaps");

        const int MaxGroupsX = 65535;

        public ComputeShader Shader { get; }
        public int ChunkCapacity { get; }
        public int PairCapacity { get; }
        public int TileCapacity { get; }

        /// <summary>Counter words of the last record (see Counter*).</summary>
        public GraphicsBuffer Counters { get; }
        /// <summary>uint4 per visible cluster: view, VG instance, cluster, static.</summary>
        public GraphicsBuffer Pairs { get; }

        readonly GraphicsBuffer m_Chunks, m_Tiles, m_Args;
        GraphicsBuffer m_NoMaterials; // one zero VGMaterial (no flags) when no material buffer exists
        readonly int m_Clear, m_CullInstances, m_CullClusters, m_WriteArgs, m_RasterClusters, m_RasterTiles;

        public AgesVsmClusterRasterizer(ComputeShader shader, int chunkCapacity = 1 << 18,
                                        int pairCapacity = 1 << 19, int tileCapacity = 1 << 18)
        {
            Shader = shader != null ? shader : throw new ArgumentNullException(nameof(shader));
            ChunkCapacity = chunkCapacity;
            PairCapacity = pairCapacity;
            TileCapacity = tileCapacity;
            m_Clear = shader.FindKernel("Clear");
            m_CullInstances = shader.FindKernel("CullInstances");
            m_CullClusters = shader.FindKernel("CullClusters");
            m_WriteArgs = shader.FindKernel("WriteArgs");
            m_RasterClusters = shader.FindKernel("RasterClusters");
            m_RasterTiles = shader.FindKernel("RasterTiles");
            m_Chunks = Structured(chunkCapacity, "AgesVsm ClusterChunks");
            Pairs = Structured(pairCapacity, "AgesVsm ClusterPairs");
            m_Tiles = Structured(tileCapacity, "AgesVsm ClusterTiles");
            Counters = new GraphicsBuffer(GraphicsBuffer.Target.Raw, CounterWords, 4) { name = "AgesVsm ClusterCounters" };
            m_Args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw, 9, 4)
            { name = "AgesVsm ClusterArgs" };
        }

        static GraphicsBuffer Structured(int count, string name) =>
            new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, 16) { name = name };

        /// <summary>True when every kernel compiled for this GPU.</summary>
        public static bool IsSupported(ComputeShader shader)
        {
            if (shader == null || !SystemInfo.supportsComputeShaders)
                return false;
            foreach (var name in new[] { "Clear", "CullInstances", "CullClusters", "WriteArgs", "RasterClusters", "RasterTiles" })
                if (!shader.HasKernel(name) || !shader.IsSupported(shader.FindKernel(name)))
                    return false;
            return true;
        }

        public void Record(CommandBuffer cmd, in Inputs i)
        {
            var cs = Shader;
            cmd.SetComputeIntParam(cs, ViewCountId, i.ViewCount);
            cmd.SetComputeIntParam(cs, InstanceCountId, i.InstanceCount);
            cmd.SetComputeIntParam(cs, ChunkCapacityId, ChunkCapacity);
            cmd.SetComputeIntParam(cs, PairCapacityId, PairCapacity);
            cmd.SetComputeIntParam(cs, TileCapacityId, TileCapacity);
            cmd.SetComputeIntParam(cs, StaticSeparateId, i.StaticSeparate ? 1 : 0);
            cmd.SetComputeFloatParam(cs, LodThresholdId, i.LodThresholdTexels);
            if (i.Constants != null)
                cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, i.Constants, 0,
                                                  AgesVsmConstants.FrameConstantWords * 4);

            cmd.SetComputeBufferParam(cs, m_Clear, CountersId, Counters);
            cmd.DispatchCompute(cs, m_Clear, 1, 1, 1);

            long items = (long)i.ViewCount * i.InstanceCount;
            if (items <= 0)
                return;
            long groups = (items + 63) / 64;

            Bind(cmd, m_CullInstances, i);
            cmd.DispatchCompute(cs, m_CullInstances, (int)Math.Min(groups, MaxGroupsX),
                                (int)((groups + MaxGroupsX - 1) / MaxGroupsX), 1);
            WriteArgs(cmd, 0);
            Bind(cmd, m_CullClusters, i);
            cmd.DispatchCompute(cs, m_CullClusters, m_Args, 0);
            WriteArgs(cmd, 1);
            Bind(cmd, m_RasterClusters, i);
            cmd.DispatchCompute(cs, m_RasterClusters, m_Args, 12);
            WriteArgs(cmd, 2);
            Bind(cmd, m_RasterTiles, i);
            cmd.DispatchCompute(cs, m_RasterTiles, m_Args, 24);
        }

        void WriteArgs(CommandBuffer cmd, int stage)
        {
            cmd.SetComputeIntParam(Shader, ArgsStageId, stage);
            cmd.SetComputeBufferParam(Shader, m_WriteArgs, CountersId, Counters);
            cmd.SetComputeBufferParam(Shader, m_WriteArgs, ArgsId, m_Args);
            cmd.DispatchCompute(Shader, m_WriteArgs, 1, 1, 1);
        }

        // The indirect-argument buffer is bound only to WriteArgs: it must not be
        // a UAV while a dispatch reads its sizes from it.
        void Bind(CommandBuffer cmd, int k, in Inputs i)
        {
            var cs = Shader;
            cmd.SetComputeBufferParam(cs, k, VirtualGeometry.VGShaderIds.Clusters, i.Clusters);
            cmd.SetComputeBufferParam(cs, k, VirtualGeometry.VGShaderIds.Vertices, i.Vertices);
            cmd.SetComputeBufferParam(cs, k, VirtualGeometry.VGShaderIds.Triangles, i.Triangles);
            cmd.SetComputeBufferParam(cs, k, VirtualGeometry.VGShaderIds.Instances, i.VgInstances);
            cmd.SetComputeBufferParam(cs, k, VirtualGeometry.VGShaderIds.Materials, MaterialsOf(i));
            cmd.SetComputeTextureParam(cs, k, BaseMapsId, i.BaseMaps != null ? i.BaseMaps : VirtualGeometry.Raster.VGGpuRaster.BaseMapsOrWhite);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.RasterViews, i.RasterViews);
            cmd.SetComputeBufferParam(cs, k, ClusterInstancesId, i.ClusterInstances);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.DynamicPrimitives, i.DynamicPrimitives);
            cmd.SetComputeBufferParam(cs, k, ChunksId, m_Chunks);
            cmd.SetComputeBufferParam(cs, k, PairsId, Pairs);
            cmd.SetComputeBufferParam(cs, k, TilesId, m_Tiles);
            cmd.SetComputeBufferParam(cs, k, CountersId, Counters);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, i.Pool);
            if (i.UncachedPageRects != null)
                cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.UncachedPageRects, i.UncachedPageRects);
            if (i.Constants != null)
            {
                cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageTable, i.PageTable);
                cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageFlags, i.PageFlags);
            }
        }

        GraphicsBuffer MaterialsOf(in Inputs i)
        {
            if (i.Materials != null) return i.Materials;
            if (VirtualGeometry.VGScene.MaterialBuffer != null) return VirtualGeometry.VGScene.MaterialBuffer;
            m_NoMaterials ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, VirtualGeometry.VGLayout.MaterialStride)
            { name = "AgesVsm NoMaterials" };
            return m_NoMaterials;
        }

        public void Dispose()
        {
            m_NoMaterials?.Dispose();
            m_Chunks.Dispose();
            Pairs.Dispose();
            m_Tiles.Dispose();
            Counters.Dispose();
            m_Args.Dispose();
        }
    }
}
