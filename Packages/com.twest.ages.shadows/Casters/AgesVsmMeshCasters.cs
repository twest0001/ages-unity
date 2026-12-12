// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: MeshRenderer and SkinnedMeshRenderer shadow casters (DESIGN
// section 9). One caster and one instance record per renderer.
using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using Object = UnityEngine.Object;

namespace Ages.Shadows.Casters
{
    /// <summary>
    /// Casts every shadow-casting renderer with opaque materials through the page
    /// window rasteriser. New renderers are found every <see cref="RescanInterval"/>
    /// syncs; changes to known ones are seen every sync. Skinned meshes are baked
    /// each sync. Alpha-tested materials are drawn solid; transparent ones are not
    /// drawn.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesVsmMeshCasters : IAgesVsmCasterBackend
    {
        public static int RescanInterval = 4;
        /// <summary>Static renderers that are already registered are checked for changes once per this many syncs (they cannot move).</summary>
        public static int StaticSyncInterval = 16;

        sealed class Tracked
        {
            public Renderer Renderer;
            public MeshFilter Filter;
            public SkinnedMeshRenderer Skin;
            public Component Hint;              // AgesShadowCaster, if any
            public Mesh Baked;                  // skinned: this sync's vertices
            public Mesh Mesh;                   // what is drawn; null when not registered
            public AgesVsmCasterSlot Slot;
            public AgesVsmCasterInfo Info;
            public Matrix4x4 Matrix;
            public Bounds Bounds;
            public int FirstSubMesh;
            public ulong SubMeshMask;
            public bool HintChecked;
            public bool IsStatic;               // marked Static and not skinned: only re-read every StaticSyncInterval syncs
            public int Phase;                   // spreads the static re-reads over the interval
        }

        readonly Dictionary<Renderer, Tracked> m_Known = new Dictionary<Renderer, Tracked>();
        readonly List<(LODGroup group, LOD[] lods)> m_LodGroups = new List<(LODGroup, LOD[])>();
        readonly HashSet<Renderer> m_LodHidden = new HashSet<Renderer>();
        readonly HashSet<Renderer> m_LodShown = new HashSet<Renderer>();
        readonly List<Material> m_Materials = new List<Material>();
        readonly List<Renderer> m_Gone = new List<Renderer>();
        readonly List<AgesVsmMeshDraw> m_Draws = new List<AgesVsmMeshDraw>();
        readonly Dictionary<(Mesh, int), int> m_DrawIndex = new Dictionary<(Mesh, int), int>();
        readonly List<Vector2Int> m_DrawItems = new List<Vector2Int>();

        IAgesVsmCasterRegistry m_Registry;
        GraphicsBuffer m_DrawItemBuffer;
        bool m_DrawsDirty = true, m_ItemsDirty = true;
        int m_Sync;
        Camera m_Camera;
        ComputeShader m_Cull;
        Shader m_Depth;
        AgesVsmMeshRasterizer m_Rasterizer;
        bool? m_Supported;

        static Type s_HintType;
        static FieldInfo s_HintInvalidation, s_HintOftenMoving;

        public string Name => "Meshes";

        /// <summary>Renderers that currently have a caster.</summary>
        public int CasterCount { get; private set; }
        /// <summary>Indirect draws (distinct submeshes) built by the last sync.</summary>
        public IReadOnlyList<AgesVsmMeshDraw> Draws => m_Draws;
        /// <summary>(instance index, draw index) per drawn submesh of each caster.</summary>
        public IReadOnlyList<Vector2Int> DrawItems => m_DrawItems;
        /// <summary>Latest AGES_VSM_STAT_* words whose readback arrived.</summary>
        public readonly uint[] LastStats = new uint[(int)AgesVsmH.AGES_VSM_STAT_WORDS];

        ComputeShader Cull => m_Cull != null ? m_Cull : (m_Cull = Resources.Load<ComputeShader>("AgesVsm/AgesVsmMeshCasterCull"));
        Shader Depth => m_Depth != null ? m_Depth : (m_Depth = Resources.Load<Shader>("AgesVsm/AgesVsmShadowDepth"));

        public bool IsSupported => m_Supported ?? (m_Supported = AgesVsmMeshRasterizer.IsSupported(Cull, Depth)).Value;

        public void SyncCasters(IAgesVsmCasterRegistry registry)
        {
            if (registry == null) throw new ArgumentNullException(nameof(registry));
            if (!ReferenceEquals(registry, m_Registry))
            {
                // A new world: its records and handles are all gone.
                m_Registry = registry;
                foreach (var t in m_Known.Values)
                    t.Mesh = null;
                CasterCount = 0;
                m_DrawsDirty = true;
                m_Sync = 0;
            }
            if (m_Sync++ % Mathf.Max(1, RescanInterval) == 0)
                Rescan();
            SelectLods();

            m_Gone.Clear();
            foreach (var pair in m_Known)
            {
                var t = pair.Value;
                if (t.Renderer == null)
                {
                    Unregister(registry, t);
                    Destroy(t.Baked);
                    m_Gone.Add(pair.Key);
                    continue;
                }
                // A static caster can't move, so it is re-read now and then; one that was turned off or hidden goes at once.
                if (t.Mesh != null && t.IsStatic && StaticSyncInterval > 1 && (m_Sync + t.Phase) % StaticSyncInterval != 0 && StillCasts(t.Renderer)) continue;
                Sync(registry, t);
            }
            foreach (var r in m_Gone)
                m_Known.Remove(r);

            if (m_DrawsDirty)
                RebuildDraws();
        }

        void Rescan()
        {
            foreach (var r in Object.FindObjectsByType<MeshRenderer>())
                Track(r);
            foreach (var r in Object.FindObjectsByType<SkinnedMeshRenderer>())
                Track(r);
            m_LodGroups.Clear();
            foreach (var g in Object.FindObjectsByType<LODGroup>())
                m_LodGroups.Add((g, g.GetLODs()));
        }

        void Track(Renderer r)
        {
            if (m_Known.TryGetValue(r, out var t))
            {
                // Components may be added after the renderer was first seen.
                if (t.Filter == null && t.Skin == null) r.TryGetComponent(out t.Filter);
                if (t.Hint == null && (!t.HintChecked || m_Sync % 64 < RescanInterval)) { t.Hint = r.GetComponent("AgesShadowCaster"); t.HintChecked = true; }
                return;
            }
            t = new Tracked { Renderer = r, Skin = r as SkinnedMeshRenderer, Hint = r.GetComponent("AgesShadowCaster"), HintChecked = true };
            t.IsStatic = t.Skin == null && r.gameObject.isStatic;
            t.Phase = m_Known.Count;
            if (t.Skin == null) r.TryGetComponent(out t.Filter);
            m_Known.Add(r, t);
        }

        // The level of each LODGroup for the camera, as the renderer would pick it.
        void SelectLods()
        {
            m_LodHidden.Clear();
            m_LodShown.Clear();
            var camera = m_Camera != null ? m_Camera : Camera.main;
            foreach (var (group, lods) in m_LodGroups)
            {
                if (group == null || !group.enabled || camera == null)
                    continue;
                var scale = group.transform.lossyScale;
                float size = group.size * Mathf.Max(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z));
                float height;
                if (camera.orthographic)
                    height = size / (2f * camera.orthographicSize);
                else
                {
                    float distance = Vector3.Distance(camera.transform.position,
                                                      group.transform.TransformPoint(group.localReferencePoint));
                    height = size / Mathf.Max(1e-4f, 2f * distance * Mathf.Tan(camera.fieldOfView * 0.5f * Mathf.Deg2Rad));
                }
                height *= QualitySettings.lodBias;
                int current = 0;
                while (current < lods.Length && height < lods[current].screenRelativeTransitionHeight)
                    current++;
                for (int level = 0; level < lods.Length; level++)
                    foreach (var r in lods[level].renderers)
                        if (r != null)
                            (level == current ? m_LodShown : m_LodHidden).Add(r);
            }
        }

        static bool StillCasts(Renderer r) =>
            r.enabled && r.gameObject.activeInHierarchy && !r.forceRenderingOff && r.shadowCastingMode != ShadowCastingMode.Off;

        // Fills mesh, matrix, bounds and submeshes; false when nothing is cast.
        bool Describe(Tracked t, out Mesh mesh)
        {
            mesh = null;
            var r = t.Renderer;
            if (!r.enabled || !r.gameObject.activeInHierarchy || r.shadowCastingMode == ShadowCastingMode.Off ||
                r.forceRenderingOff || (m_LodHidden.Contains(r) && !m_LodShown.Contains(r)))
                return false;
            var source = t.Skin != null ? t.Skin.sharedMesh : t.Filter != null ? t.Filter.sharedMesh : null;
            if (source == null)
                return false;

            int first = r.isPartOfStaticBatch && r is MeshRenderer mr ? mr.subMeshStartIndex : 0;
            r.GetSharedMaterials(m_Materials);
            int count = Mathf.Min(m_Materials.Count, source.subMeshCount - first, 64);
            ulong mask = 0;
            for (int i = 0; i < count; i++)
            {
                var m = m_Materials[i];
                if (m != null && m.renderQueue <= (int)RenderQueue.GeometryLast &&
                    source.GetTopology(first + i) == MeshTopology.Triangles && source.GetIndexCount(first + i) > 0)
                    mask |= 1ul << i;
            }
            if (mask == 0)
                return false;
            if (first != t.FirstSubMesh || mask != t.SubMeshMask)
                m_DrawsDirty = true;
            t.FirstSubMesh = first;
            t.SubMeshMask = mask;

            if (t.Skin != null)
            {
                if (t.Baked == null)
                    t.Baked = new Mesh { name = "AgesVsm Skinned", hideFlags = HideFlags.HideAndDontSave };
                // With scale: the vertices are relative to the full transform.
                t.Skin.BakeMesh(t.Baked, true);
                t.Baked.RecalculateBounds();
                mesh = t.Baked;
            }
            else
                mesh = source;
            return true;
        }

        void Sync(IAgesVsmCasterRegistry registry, Tracked t)
        {
            if (!Describe(t, out var mesh))
            {
                Unregister(registry, t);
                return;
            }
            var r = t.Renderer;
            // For a statically batched renderer this is the batch's matrix, and the
            // combined mesh's bounds say nothing about this renderer's part.
            var matrix = r.localToWorldMatrix;
            var bounds = r.isPartOfStaticBatch ? ToLocal(matrix, r.bounds) : mesh.bounds;
            var info = Info(t, matrix, bounds);

            if (t.Mesh == null)
            {
                var slot = registry.Add(info, 1);
                if (!slot.IsValid)
                    return;
                t.Slot = slot;
                CasterCount++;
                m_DrawsDirty = true;
            }
            else
            {
                bool changed = t.Skin != null || t.Mesh != mesh || !t.Matrix.Equals(matrix) || !t.Bounds.Equals(bounds) ||
                               t.Info.Flags != info.Flags || t.Info.Invalidation != info.Invalidation;
                m_DrawsDirty |= t.Mesh != mesh;
                if (!changed)
                    return;
                registry.Update(t.Slot, info);
            }
            t.Mesh = mesh;
            t.Matrix = matrix;
            t.Bounds = bounds;
            t.Info = info;

            uint flags = AgesVsmH.AGES_VSM_INSTANCE_VALID | AgesVsmH.AGES_VSM_INSTANCE_CAST_SHADOW;
            if ((info.Flags & AgesVsmCasterFlags.Hidden) != 0)
                flags |= AgesVsmH.AGES_VSM_INSTANCE_HIDDEN;
            Span<AgesVsmGpuInstance> record = stackalloc AgesVsmGpuInstance[1];
            record[0] = AgesVsmGpuInstance.From(matrix, bounds, t.Slot.PrimitiveIndex, flags);
            registry.WriteInstances(t.Slot, record);
        }

        static Bounds ToLocal(Matrix4x4 localToWorld, Bounds world)
        {
            var inverse = localToWorld.inverse;
            var local = new Bounds(inverse.MultiplyPoint3x4(world.center), Vector3.zero);
            for (int corner = 0; corner < 8; corner++)
            {
                var e = world.extents;
                var offset = new Vector3((corner & 1) != 0 ? e.x : -e.x, (corner & 2) != 0 ? e.y : -e.y,
                                         (corner & 4) != 0 ? e.z : -e.z);
                local.Encapsulate(inverse.MultiplyPoint3x4(world.center + offset));
            }
            return local;
        }

        AgesVsmCasterInfo Info(Tracked t, Matrix4x4 matrix, Bounds bounds)
        {
            float scale = Mathf.Max(((Vector3)matrix.GetColumn(0)).magnitude, ((Vector3)matrix.GetColumn(1)).magnitude,
                                    ((Vector3)matrix.GetColumn(2)).magnitude);
            var info = new AgesVsmCasterInfo
            {
                Flags = AgesVsmCasterFlags.CastShadow,
                Invalidation = AgesVsmInvalidation.Auto,
                BoundsCenter = matrix.MultiplyPoint3x4(bounds.center),
                BoundsRadius = bounds.extents.magnitude * scale,
            };
            if (t.Renderer.shadowCastingMode == ShadowCastingMode.ShadowsOnly)
                info.Flags |= AgesVsmCasterFlags.Hidden;
            if (t.Skin != null)
            {
                info.Flags |= AgesVsmCasterFlags.Deformable;
                info.Invalidation = AgesVsmInvalidation.Always;
            }
            ApplyHint(t.Hint, ref info);
            return info;
        }

        // AgesShadowCaster lives in the binding's runtime assembly; its two fields
        // are read by name so this assembly builds with or without it.
        static void ApplyHint(Component hint, ref AgesVsmCasterInfo info)
        {
            if (hint == null)
                return;
            if (s_HintType != hint.GetType())
            {
                s_HintType = hint.GetType();
                s_HintInvalidation = s_HintType.GetField("invalidation");
                s_HintOftenMoving = s_HintType.GetField("oftenMoving");
            }
            if (s_HintInvalidation?.GetValue(hint) is AgesVsmInvalidation mode && mode != AgesVsmInvalidation.Auto)
                info.Invalidation = mode;
            if (s_HintOftenMoving?.GetValue(hint) is bool often && often)
                info.Flags |= AgesVsmCasterFlags.OftenMoving;
        }

        void Unregister(IAgesVsmCasterRegistry registry, Tracked t)
        {
            if (t.Mesh == null)
                return;
            registry.Remove(t.Slot);
            t.Mesh = null;
            CasterCount--;
            m_DrawsDirty = true;
        }

        void RebuildDraws()
        {
            m_Draws.Clear();
            m_DrawIndex.Clear();
            m_DrawItems.Clear();
            foreach (var t in m_Known.Values)
            {
                if (t.Mesh == null)
                    continue;
                for (int i = 0; i < 64; i++)
                {
                    if ((t.SubMeshMask & (1ul << i)) == 0)
                        continue;
                    var key = (t.Mesh, t.FirstSubMesh + i);
                    if (!m_DrawIndex.TryGetValue(key, out int draw))
                    {
                        draw = m_Draws.Count;
                        m_DrawIndex.Add(key, draw);
                        m_Draws.Add(new AgesVsmMeshDraw { Mesh = t.Mesh, SubMesh = t.FirstSubMesh + i });
                    }
                    m_DrawItems.Add(new Vector2Int(t.Slot.FirstInstance, draw));
                }
            }
            m_DrawsDirty = false;
            m_ItemsDirty = true;
        }

        /// <summary>The draw items as a GPU buffer, rebuilt when the set changed.</summary>
        public GraphicsBuffer DrawItemBuffer()
        {
            int count = Mathf.Max(1, m_DrawItems.Count);
            if (m_DrawItemBuffer == null || m_DrawItemBuffer.count < count)
            {
                m_DrawItemBuffer?.Dispose();
                m_DrawItemBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.NextPowerOfTwo(count), 8)
                { name = "AgesVsm DrawItems" };
                m_ItemsDirty = true;
            }
            if (m_ItemsDirty)
            {
                m_DrawItemBuffer.SetData(m_DrawItems);
                m_ItemsDirty = false;
            }
            return m_DrawItemBuffer;
        }

        class PassData
        {
            public AgesVsmMeshCasters self;
            public AgesVsmFrameContext ctx;
            public int viewCount;
            public GraphicsBuffer items;
            public bool useHzb;
        }

        public void RecordRaster(RenderGraph rg, AgesVsmFrameContext ctx)
        {
            m_Camera = ctx.Camera;
            if (m_DrawItems.Count == 0 || ctx.RasterViewCount == 0 || !IsSupported)
                return;
            m_Rasterizer ??= new AgesVsmMeshRasterizer(Cull, Depth);

            using var builder = rg.AddUnsafePass<PassData>("AgesVsm Mesh Casters", out var data);
            data.self = this;
            data.ctx = ctx;
            data.viewCount = ctx.RasterViewCount;
            data.items = DrawItemBuffer();
            builder.UseBuffer(ctx.Constants, AccessFlags.Read);
            builder.UseTexture(ctx.PhysicalPool, AccessFlags.ReadWrite);
            builder.UseTexture(ctx.PageTable, AccessFlags.Read);
            builder.UseTexture(ctx.PageFlags, AccessFlags.Read);
            if (ctx.ReceiverMask.IsValid()) builder.UseTexture(ctx.ReceiverMask, AccessFlags.Read);
            builder.UseBuffer(ctx.RasterViewBuffer, AccessFlags.Read);
            builder.UseBuffer(ctx.Instances, AccessFlags.Read);
            builder.UseBuffer(ctx.DynamicPrimitives, AccessFlags.Read);
            builder.UseBuffer(ctx.UncachedPageRects, AccessFlags.Read);
            // Set by the pipeline's occluder HZB pass, when it ran before this one.
            data.useHzb = ctx.HzbValid && ctx.Hzb.IsValid();
            if (data.useHzb)
            {
                builder.UseTexture(ctx.Hzb, AccessFlags.Read);
                builder.UseBuffer(ctx.AllocatedPageRects, AccessFlags.Read);
            }
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext g) =>
                d.self.Execute(CommandBufferHelpers.GetNativeCommandBuffer(g.cmd), d));
        }

        void Execute(CommandBuffer cmd, PassData d)
        {
            var ctx = d.ctx;
            m_Rasterizer.Record(cmd, new AgesVsmMeshRasterizer.Inputs
            {
                Draws = m_Draws,
                DrawItems = d.items,
                DrawItemCount = m_DrawItems.Count,
                RasterViews = ctx.RasterViewBuffer,
                ViewCount = d.viewCount,
                Instances = ctx.Instances,
                DynamicPrimitives = ctx.DynamicPrimitives,
                Constants = ctx.Constants,
                UncachedPageRects = ctx.UncachedPageRects,
                Pool = ctx.PhysicalPool,
                PageTable = ctx.PageTable,
                PageFlags = ctx.PageFlags,
                StaticSeparate = ctx.StaticSeparate,
                UseReceiverMask = ctx.ReceiverMask.IsValid(),
                ReceiverMask = ctx.ReceiverMask.IsValid() ? (RenderTargetIdentifier)ctx.ReceiverMask : default,
                UseHzb = d.useHzb,
                Hzb = d.useHzb ? (RenderTargetIdentifier)ctx.Hzb : default,
                AllocatedPageRects = d.useHzb ? (GraphicsBuffer)ctx.AllocatedPageRects : null,
            });
            cmd.RequestAsyncReadback(m_Rasterizer.Stats, request =>
            {
                if (!request.hasError)
                    request.GetData<uint>().CopyTo(LastStats);
            });
        }

        static void Destroy(Object o)
        {
            if (o != null)
                CoreUtils.Destroy(o);
        }

        public void Dispose()
        {
            foreach (var t in m_Known.Values)
                Destroy(t.Baked);
            m_Known.Clear();
            m_Draws.Clear();
            m_DrawItems.Clear();
            m_Rasterizer?.Dispose();
            m_Rasterizer = null;
            m_DrawItemBuffer?.Dispose();
            m_DrawItemBuffer = null;
            m_Registry = null;
            m_DrawsDirty = m_ItemsDirty = true;
        }
    }
}
