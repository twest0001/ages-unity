// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: virtual-geometry instances as shadow casters (DESIGN section 10).
// Uses only VG's public scene API and GPU buffers.
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using VirtualGeometry;

namespace Ages.Shadows.Casters.Clusters
{
    /// <summary>
    /// One AGES caster per VG instance, rasterised in compute from VG's cluster
    /// buffers. VG exposes no instance ids, so instances are matched between
    /// frames by their transform, bounds and cluster count: an unchanged one keeps
    /// its caster (and its cached pages), a changed transform is a move.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesVsmClusterCasters : IAgesVsmCasterBackend
    {
        /// <summary>Allowed simplification error, in shadow texels.</summary>
        public static float LodThresholdTexels = 1f;

        readonly struct Key : IEquatable<Key>
        {
            readonly Vector4 m_Row0, m_Row1, m_Row2;
            readonly Shape m_Shape;

            public Key(in VGInstance i)
            {
                m_Row0 = i.localToWorld0;
                m_Row1 = i.localToWorld1;
                m_Row2 = i.localToWorld2;
                m_Shape = new Shape(i);
            }

            public bool Equals(Key o) => m_Row0.Equals(o.m_Row0) && m_Row1.Equals(o.m_Row1) &&
                                         m_Row2.Equals(o.m_Row2) && m_Shape.Equals(o.m_Shape);
            public override int GetHashCode() => HashCode.Combine(m_Row0, m_Row1, m_Row2, m_Shape);
        }

        // What an instance keeps when it moves.
        readonly struct Shape : IEquatable<Shape>
        {
            readonly Vector3 m_Center, m_Extents;
            readonly uint m_Clusters;

            public Shape(in VGInstance i)
            {
                m_Center = i.localBoundsCenter;
                m_Extents = i.localBoundsExtents;
                m_Clusters = i.clusterCount;
            }

            public bool Equals(Shape o) => m_Clusters == o.m_Clusters && m_Center.Equals(o.m_Center) && m_Extents.Equals(o.m_Extents);
            public override int GetHashCode() => HashCode.Combine(m_Center, m_Extents, m_Clusters);
        }

        sealed class Tracked
        {
            public Key Key;
            public Shape Shape;
            public AgesVsmCasterSlot Slot;
            public int VgIndex;
            public bool Seen;
        }

        List<Tracked> m_Tracked = new List<Tracked>();
        IAgesVsmCasterRegistry m_Registry;
        int m_Version = -1;
        uint2[] m_InstanceData = Array.Empty<uint2>();
        GraphicsBuffer m_InstanceBuffer;
        bool m_InstanceDataDirty;
        ComputeShader m_Shader;
        AgesVsmClusterRasterizer m_Rasterizer;
        bool? m_Supported;

        struct uint2 { public uint x, y; }

        public string Name => "Virtual geometry clusters";

        /// <summary>VG instances that currently have a caster.</summary>
        public int CasterCount => m_Tracked.Count;

        /// <summary>Counters of the latest raster whose readback arrived, as AGES_VSM_STAT_* words.</summary>
        public readonly uint[] LastStats = new uint[(int)AgesVsmH.AGES_VSM_STAT_WORDS];
        /// <summary>AGES_VSM_OVERFLOW_* bits of the latest readback.</summary>
        public uint LastOverflowFlags { get; private set; }

        ComputeShader Shader => m_Shader != null ? m_Shader : (m_Shader = Resources.Load<ComputeShader>("AgesVsm/AgesVsmClusterRaster"));

        public bool IsSupported => m_Supported ?? (m_Supported = AgesVsmClusterRasterizer.IsSupported(Shader)).Value;

        public void SyncCasters(IAgesVsmCasterRegistry registry)
        {
            if (registry == null) throw new ArgumentNullException(nameof(registry));
            if (!ReferenceEquals(registry, m_Registry))
            {
                // A new world: its records and handles are all gone.
                m_Registry = registry;
                m_Tracked.Clear();
                m_Version = -1;
            }
            if (!VGScene.Enabled)
            {
                // VG shows ordinary fallback renderers instead; the mesh path casts those.
                foreach (var t in m_Tracked)
                    registry.Remove(t.Slot);
                m_Tracked.Clear();
                m_Version = -1;
                return;
            }

            VGScene.EnsureGpuData();
            if (VGScene.Version == m_Version)
                return;
            m_Version = VGScene.Version;

            var instances = VGScene.Instances;
            var byKey = new Dictionary<Key, Queue<Tracked>>();
            foreach (var t in m_Tracked)
            {
                t.Seen = false;
                if (!byKey.TryGetValue(t.Key, out var q))
                    byKey.Add(t.Key, q = new Queue<Tracked>());
                q.Enqueue(t);
            }

            var next = new Tracked[instances.Count];
            for (int i = 0; i < instances.Count; i++)
                if (byKey.TryGetValue(new Key(instances[i]), out var q) && q.Count > 0)
                {
                    next[i] = q.Dequeue();
                    next[i].Seen = true;
                }

            var byShape = new Dictionary<Shape, Queue<Tracked>>();
            foreach (var t in m_Tracked)
            {
                if (t.Seen) continue;
                if (!byShape.TryGetValue(t.Shape, out var q))
                    byShape.Add(t.Shape, q = new Queue<Tracked>());
                q.Enqueue(t);
            }

            var moved = new bool[instances.Count];
            for (int i = 0; i < instances.Count; i++)
                if (next[i] == null && byShape.TryGetValue(new Shape(instances[i]), out var q) && q.Count > 0)
                {
                    next[i] = q.Dequeue();
                    next[i].Seen = true;
                    moved[i] = true;
                }

            // Removals first, so their instance records are free for the additions.
            foreach (var t in m_Tracked)
                if (!t.Seen)
                    registry.Remove(t.Slot);

            var record = new AgesVsmGpuInstance[1];
            m_Tracked = new List<Tracked>(instances.Count);
            for (int i = 0; i < instances.Count; i++)
            {
                var inst = instances[i];
                var t = next[i];
                bool write = false;
                if (t == null)
                {
                    var slot = registry.Add(Info(inst), 1);
                    if (!slot.IsValid)
                    {
                        m_Version = -1; // out of room: try again next frame
                        continue;
                    }
                    t = new Tracked { Slot = slot };
                    write = true;
                }
                else if (moved[i])
                {
                    registry.Update(t.Slot, Info(inst));
                    write = true;
                }
                write |= t.VgIndex != i;
                t.Key = new Key(inst);
                t.Shape = new Shape(inst);
                t.VgIndex = i;
                m_Tracked.Add(t);
                if (!write)
                    continue;
                record[0] = Record(inst, t.Slot.PrimitiveIndex, i);
                registry.WriteInstances(t.Slot, record);
            }

            int count = Mathf.Max(1, instances.Count);
            if (m_InstanceData.Length != count)
                m_InstanceData = new uint2[count];
            Array.Clear(m_InstanceData, 0, m_InstanceData.Length);
            foreach (var t in m_Tracked)
                m_InstanceData[t.VgIndex] = new uint2 { x = t.Slot.PrimitiveIndex, y = 1 };
            m_InstanceDataDirty = true;
        }

        static AgesVsmCasterInfo Info(in VGInstance i)
        {
            return new AgesVsmCasterInfo
            {
                Flags = AgesVsmCasterFlags.CastShadow | AgesVsmCasterFlags.Clustered,
                Invalidation = AgesVsmInvalidation.Auto,
                BoundsCenter = VGLodMath.TransformPoint(i, i.localBoundsCenter),
                BoundsRadius = i.localBoundsExtents.magnitude * i.maxScale,
            };
        }

        static unsafe AgesVsmGpuInstance Record(in VGInstance i, uint primitiveIndex, int vgIndex)
        {
            var m = Matrix4x4.identity;
            m.SetRow(0, i.localToWorld0);
            m.SetRow(1, i.localToWorld1);
            m.SetRow(2, i.localToWorld2);
            var r = AgesVsmGpuInstance.From(m, new Bounds(i.localBoundsCenter, i.localBoundsExtents * 2f), primitiveIndex,
                                            AgesVsmH.AGES_VSM_INSTANCE_VALID | AgesVsmH.AGES_VSM_INSTANCE_CAST_SHADOW |
                                            AgesVsmH.AGES_VSM_INSTANCE_CLUSTERED);
            r.user[0] = (uint)vgIndex;
            return r;
        }

        class PassData
        {
            public AgesVsmClusterCasters self;
            public AgesVsmFrameContext ctx;
            public int viewCount, instanceCount;
        }

        public void RecordRaster(RenderGraph rg, AgesVsmFrameContext ctx)
        {
            if (m_Tracked.Count == 0 || ctx.RasterViewCount == 0 || !IsSupported || VGScene.ClusterBuffer == null)
                return;
            m_Rasterizer ??= new AgesVsmClusterRasterizer(Shader);
            if (m_InstanceBuffer == null || m_InstanceBuffer.count < m_InstanceData.Length)
            {
                m_InstanceBuffer?.Dispose();
                m_InstanceBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured,
                                                      Mathf.NextPowerOfTwo(m_InstanceData.Length), 8)
                { name = "AgesVsm ClusterInstances" };
                m_InstanceDataDirty = true;
            }
            if (m_InstanceDataDirty)
            {
                m_InstanceBuffer.SetData(m_InstanceData);
                m_InstanceDataDirty = false;
            }

            using var builder = rg.AddUnsafePass<PassData>("AgesVsm Cluster Casters", out var data);
            data.self = this;
            data.ctx = ctx;
            data.viewCount = ctx.RasterViewCount;
            data.instanceCount = VGScene.InstanceCount;
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.ReadWrite);
            builder.UseTexture(ctx.PageTable, AccessFlags.Read);
            builder.UseTexture(ctx.PageFlags, AccessFlags.Read);
            builder.UseBuffer(ctx.RasterViewBuffer, AccessFlags.Read);
            builder.UseBuffer(ctx.DynamicPrimitives, AccessFlags.Read);
            builder.UseBuffer(ctx.UncachedPageRects, AccessFlags.Read);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext g) =>
                d.self.Execute(CommandBufferHelpers.GetNativeCommandBuffer(g.cmd), d));
        }

        void Execute(CommandBuffer cmd, PassData d)
        {
            var ctx = d.ctx;
            m_Rasterizer.Record(cmd, new AgesVsmClusterRasterizer.Inputs
            {
                Clusters = VGScene.ClusterBuffer,
                Vertices = VGScene.VertexBuffer,
                Triangles = VGScene.TriangleBuffer,
                VgInstances = VGScene.InstanceBuffer,
                Materials = VGScene.MaterialBuffer,                                // alpha clip
                BaseMaps = VirtualGeometry.Raster.VGGpuRaster.BaseMapsOrWhite,
                RasterViews = ctx.RasterViewBuffer,
                ClusterInstances = m_InstanceBuffer,
                DynamicPrimitives = ctx.DynamicPrimitives,
                Constants = ctx.Constants,
                UncachedPageRects = ctx.UncachedPageRects,
                Pool = ctx.PhysicalPool,
                PageTable = ctx.PageTable,
                PageFlags = ctx.PageFlags,
                ViewCount = d.viewCount,
                InstanceCount = d.instanceCount,
                StaticSeparate = ctx.StaticSeparate,
                LodThresholdTexels = LodThresholdTexels,
            });
            cmd.RequestAsyncReadback(m_Rasterizer.Counters, OnCounters);
        }

        void OnCounters(AsyncGPUReadbackRequest request)
        {
            if (request.hasError)
                return;
            NativeArray<uint> c = request.GetData<uint>();
            Array.Clear(LastStats, 0, LastStats.Length);
            LastStats[AgesVsmH.AGES_VSM_STAT_CLUSTERS_SW] = c[AgesVsmClusterRasterizer.CounterPairs];
            LastStats[AgesVsmH.AGES_VSM_STAT_TRIANGLES] = c[AgesVsmClusterRasterizer.CounterTriangles];
            LastStats[AgesVsmH.AGES_VSM_STAT_CLUSTER_INSTANCES_MAIN] = c[AgesVsmClusterRasterizer.CounterInstances];
            bool dropped = c[AgesVsmClusterRasterizer.CounterDroppedChunks] != 0 ||
                           c[AgesVsmClusterRasterizer.CounterDroppedPairs] != 0 ||
                           c[AgesVsmClusterRasterizer.CounterDroppedTiles] != 0;
            LastOverflowFlags = dropped ? AgesVsmH.AGES_VSM_OVERFLOW_VISIBLE_INSTANCES : 0u;
        }

        public void Dispose()
        {
            m_Rasterizer?.Dispose();
            m_Rasterizer = null;
            m_InstanceBuffer?.Dispose();
            m_InstanceBuffer = null;
            m_Tracked.Clear();
            m_Registry = null;
            m_Version = -1;
        }
    }
}
