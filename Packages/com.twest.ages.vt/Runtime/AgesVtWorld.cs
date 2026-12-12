// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Vt
{
    /// <summary>
    /// The scene's virtual textures: one library context, the atlases and page tables
    /// behind it, and the arrays of the last update. The renderer feature draws what
    /// this decided.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesVtWorld
    {
        internal const int MaxPages = 64;
        internal const int MaxPagesEditor = 512;
        const int MaxWrites = 1 << 16;
        const int MaxRanges = (int)(AgesVtH.AGES_VT_MAX_TEXTURES * AgesVtH.AGES_VT_MAX_LEVELS);
        const int MaxTextures = (int)AgesVtH.AGES_VT_MAX_TEXTURES;

        internal sealed class Pool
        {
            public (uint, uint, uint, uint, uint, uint, uint) key;
            public AgesVtPool handle;
            public RenderTexture[] layers;
            public int pageTexels;
            public int users;
        }

        internal sealed class Entry
        {
            public AgesVirtualTextureVolume volume;
            public AgesVtTexture handle;
            public Pool pool;
            public RenderTexture pageTable;
            public int tableId = -1;
            public uint contents;
            public bool dirty = true;
            public bool live => handle.id != 0;
        }

        static readonly List<Entry> s_Entries = new List<Entry>();
        static readonly List<Pool> s_Pools = new List<Pool>();
        static AgesVt s_Context;
        static ulong s_Frame;
        static int s_LastRendered = -1;
        static bool s_Hooked;

        internal static NativeArray<AgesVtPage> Pages;
        internal static NativeArray<AgesVtTableWrite> Writes;
        internal static NativeArray<AgesVtTableRange> Ranges;
        internal static NativeArray<AgesVtGpuTexture> Constants;
        internal static NativeArray<ulong> Discarded;
        internal static GraphicsBuffer WriteBuffer;
        internal static GraphicsBuffer ConstantBuffer;
        internal static AgesVtFrameOutput Output;
        /// <summary>An update has results that no pass has drawn yet.</summary>
        internal static bool Pending;
        internal static Vector3 RenderOrigin;

        /// <summary>Budgets of the next update; null uses the library's defaults.</summary>
        public static AgesVirtualTextureQuality Quality { get; set; }

        /// <summary>Debug view: surfaces are tinted by the level of the page they show.</summary>
        public static bool ShowMipLevels { get; set; }

        public static bool HasVolumes => s_Entries.Count > 0;

        /// <summary>
        /// A zeroed constant buffer, bound while there is nothing to sample: some
        /// graphics APIs skip a draw whose structured buffer is not set.
        /// </summary>
        internal static GraphicsBuffer InactiveConstants;

        /// <summary>Tells the sampling shaders that there is no virtual texture.</summary>
        internal static void BindInactive()
        {
            Shader.SetGlobalInteger("_AgesVtValid", 0);
            if (InactiveConstants != null) Shader.SetGlobalBuffer("_AgesVtConstants", InactiveConstants);
        }
        /// <summary>Statistics of the last update.</summary>
        public static AgesVtFrameOutput Statistics => Output;
        public static ulong Frame => s_Frame;

        /// <summary>
        /// The GPU resources behind a volume's texture, for debug views: the page table
        /// and the first atlas layer. False until the volume has a live texture.
        /// </summary>
        public static bool TryGetTextures(AgesVirtualTextureVolume volume, out RenderTexture pageTable, out RenderTexture atlas)
        {
            var e = Find(volume);
            bool live = e != null && e.live;
            pageTable = live ? e.pageTable : null;
            atlas = live ? e.pool.layers[0] : null;
            return live;
        }

        // ---- registration -----------------------------------------------------

        internal static void Register(AgesVirtualTextureVolume volume)
        {
            Hook();
            if (Find(volume) == null) s_Entries.Add(new Entry { volume = volume });
        }

        internal static void Unregister(AgesVirtualTextureVolume volume)
        {
            var e = Find(volume);
            if (e == null) return;
            DestroyTexture(e);
            s_Entries.Remove(e);
            if (s_Entries.Count == 0) Shutdown();
        }

        internal static void MarkDirty(AgesVirtualTextureVolume volume)
        {
            var e = Find(volume);
            if (e != null) e.dirty = true;
        }

        internal static void VolumeMoved(AgesVirtualTextureVolume volume)
        {
            var e = Find(volume);
            if (e == null || !e.live || !VtSystem.TryGetBackend(out var b)) return;
            if (!volume.TryGetNative(out var v)) return;
            AgesCore.Check(b.api.texture_set_volume(b.ctx, s_Context, e.handle, &v), "texture_set_volume");
        }

        static Entry Find(AgesVirtualTextureVolume volume)
        {
            foreach (var e in s_Entries)
                if (e.volume == volume) return e;
            return null;
        }

        /// <summary>Something under these world bounds changed: re-render the pages there.</summary>
        public static void Invalidate(Bounds bounds, bool urgent = false)
        {
            if (s_Context.id == 0 || !VtSystem.TryGetBackend(out var b)) return;
            double* lo = stackalloc double[3] { bounds.min.x, bounds.min.y, bounds.min.z };
            double* hi = stackalloc double[3] { bounds.max.x, bounds.max.y, bounds.max.z };
            uint priority = urgent ? AgesVtH.AGES_VT_INVALIDATE_HIGH : AgesVtH.AGES_VT_INVALIDATE_NORMAL;
            foreach (var e in s_Entries)
                if (e.live)
                    AgesCore.Check(b.api.invalidate(b.ctx, s_Context, e.handle, lo, hi, priority), "invalidate");
        }

        /// <summary>Drops every cached page.</summary>
        public static void Flush()
        {
            if (s_Context.id == 0 || !VtSystem.TryGetBackend(out var b)) return;
            AgesCore.Check(b.api.flush(b.ctx, s_Context), "flush");
        }

        // ---- lifetime -----------------------------------------------------------

        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            VtSystem.Handle.Closed += Forget;
            Application.quitting += Shutdown;
#if UNITY_EDITOR
            // The library outlives a script reload; our handles would not.
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Shutdown;
#endif
        }

        static bool EnsureContext(in VtBackend b)
        {
            if (s_Context.id != 0) return true;
            Hook(); // the arrays below are freed by Shutdown: before a script reload and at quit
            AgesVt context;
            AgesCore.Check(b.api.create(b.ctx, &context), "create");
            s_Context = context;
            Pages = new NativeArray<AgesVtPage>(MaxPagesEditor, Allocator.Persistent);
            Writes = new NativeArray<AgesVtTableWrite>(MaxWrites, Allocator.Persistent);
            Ranges = new NativeArray<AgesVtTableRange>(MaxRanges, Allocator.Persistent);
            Constants = new NativeArray<AgesVtGpuTexture>(MaxTextures, Allocator.Persistent);
            Discarded = new NativeArray<ulong>(MaxPagesEditor, Allocator.Persistent);
            WriteBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxWrites, sizeof(AgesVtTableWrite));
            ConstantBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxTextures, sizeof(AgesVtGpuTexture));
            return true;
        }

        /// <summary>Destroys the context and every GPU resource; volumes stay registered.</summary>
        public static void Shutdown()
        {
            try
            {
                if (s_Context.id != 0 && VtSystem.TryGetBackend(out var b))
                {
                    foreach (var e in s_Entries) DestroyTexture(e);
                    AgesCore.Check(b.api.destroy(b.ctx, s_Context), "destroy");
                }
            }
            finally { Forget(); } // the native arrays go even when the library refuses
        }

        // The library is gone (or going): drop what refers to it.
        static void Forget()
        {
            BindInactive();   // before the buffers and textures go
            s_Context = default;
            Pending = false;
            foreach (var e in s_Entries)
            {
                e.handle = default;
                e.pool = null;
                e.tableId = -1;
                e.dirty = true;
                Release(ref e.pageTable);
            }
            foreach (var p in s_Pools)
                for (int i = 0; i < p.layers.Length; i++) Release(ref p.layers[i]);
            s_Pools.Clear();
            if (Pages.IsCreated) Pages.Dispose();
            if (Writes.IsCreated) Writes.Dispose();
            if (Ranges.IsCreated) Ranges.Dispose();
            if (Constants.IsCreated) Constants.Dispose();
            if (Discarded.IsCreated) Discarded.Dispose();
            WriteBuffer?.Dispose();
            ConstantBuffer?.Dispose();
            WriteBuffer = ConstantBuffer = null;
        }

        static void Release(ref RenderTexture rt)
        {
            if (rt == null) return;
            rt.Release();
            if (Application.isPlaying) UnityEngine.Object.Destroy(rt);
            else UnityEngine.Object.DestroyImmediate(rt);
            rt = null;
        }

        static void DestroyTexture(Entry e)
        {
            if (e.live && VtSystem.TryGetBackend(out var b))
                AgesCore.Check(b.api.texture_destroy(b.ctx, s_Context, e.handle), "texture_destroy");
            e.handle = default;
            e.tableId = -1;
            Release(ref e.pageTable);
            var pool = e.pool;
            e.pool = null;
            if (pool == null || --pool.users > 0) return;
            if (VtSystem.TryGetBackend(out var bp))
                AgesCore.Check(bp.api.pool_destroy(bp.ctx, s_Context, pool.handle), "pool_destroy");
            for (int i = 0; i < pool.layers.Length; i++) Release(ref pool.layers[i]);
            s_Pools.Remove(pool);
        }

        static void CreateTexture(in VtBackend b, Entry e)
        {
            e.dirty = false;
            var asset = e.volume.virtualTexture;
            if (asset == null || !e.volume.TryGetNative(out var volume)) return;
            var settings = asset.ToNative();
            AgesVtPoolDesc poolDesc;
            AgesVtTextureDesc desc;
            AgesCore.Check(b.api.describe_rvt(b.ctx, &settings, &volume, &poolDesc, &desc), "describe_rvt");

            var key = (poolDesc.tile_size, poolDesc.tile_border, poolDesc.layer_count, poolDesc.width_in_pages,
                       poolDesc.layer_format[0], poolDesc.layer_format[1], poolDesc.layer_flags[0]);
            Pool pool = s_Pools.Find(p => p.key.Equals(key));
            if (pool == null)
            {
                AgesVtPool handle;
                AgesCore.Check(b.api.pool_create(b.ctx, s_Context, &poolDesc, &handle), "pool_create");
                pool = new Pool { key = key, handle = handle, layers = new RenderTexture[poolDesc.layer_count] };
                pool.pageTexels = (int)(poolDesc.tile_size + 2 * poolDesc.tile_border);
                int atlas = (int)poolDesc.width_in_pages * pool.pageTexels;
                for (int i = 0; i < pool.layers.Length; i++)
                    pool.layers[i] = CreateAtlas(atlas, poolDesc.layer_format[i], poolDesc.layer_flags[i], i);
                s_Pools.Add(pool);
            }

            desc.pool = pool.handle;
            if (asset.continuousUpdate) desc.flags |= AgesVtH.AGES_VT_TEXTURE_CONTINUOUS_UPDATE;
            AgesVtTexture texture;
            int result = b.api.texture_create(b.ctx, s_Context, &desc, &texture);
            if (result < 0)
            {
                Debug.LogError($"[ages:vt] {e.volume.name}: texture_create failed ({AgesCore.ResultName(result)}). A pool too small for the locked pages is the usual cause.", e.volume);
                return;
            }
            pool.users++;
            e.pool = pool;
            e.handle = texture;
            e.contents = desc.material_type;
            var info = new AgesVtTextureInfo { size = (uint)sizeof(AgesVtTextureInfo), version = AgesVtH.AGES_VT_TEXTURE_INFO_VERSION };
            AgesCore.Check(b.api.texture_info(b.ctx, s_Context, texture, &info), "texture_info");
            e.tableId = (int)info.table_id;
            var table = new RenderTextureDescriptor((int)info.page_table_width, (int)info.page_table_height)
            {
                graphicsFormat = GraphicsFormat.R32_UInt,
                depthStencilFormat = GraphicsFormat.None,
                useMipMap = true,
                autoGenerateMips = false,
                mipCount = (int)info.page_table_mips,
            };
            e.pageTable = new RenderTexture(table) { name = "AgesVtPageTable", filterMode = FilterMode.Point, hideFlags = HideFlags.HideAndDontSave };
            e.pageTable.Create();
        }

        static RenderTexture CreateAtlas(int size, uint format, uint flags, int layer)
        {
            var graphics = format == AgesVtH.AGES_VT_FORMAT_R16 ? GraphicsFormat.R16_UNorm
                : (flags & AgesVtH.AGES_VT_LAYER_SRGB) != 0 ? GraphicsFormat.B8G8R8A8_SRGB
                : GraphicsFormat.B8G8R8A8_UNorm;
            var rt = new RenderTexture(new RenderTextureDescriptor(size, size, graphics, GraphicsFormat.None))
            {
                name = "AgesVtAtlas" + layer,
                filterMode = FilterMode.Bilinear,
                wrapMode = TextureWrapMode.Clamp,
                anisoLevel = 8,
                hideFlags = HideFlags.HideAndDontSave,
            };
            rt.Create();
            return rt;
        }

        // ---- the frame ------------------------------------------------------------

        /// <summary>Words read back from a feedback target. The target holds the complement of each word.</summary>
        internal static void SubmitFeedback(NativeArray<uint> inverted, ulong frameRendered)
        {
            if (s_Context.id == 0 || !VtSystem.TryGetBackend(out var b)) return;
            var words = new NativeArray<uint>(inverted.Length, Allocator.Temp, NativeArrayOptions.UninitializedMemory);
            for (int i = 0; i < words.Length; i++) words[i] = ~inverted[i];
            AgesCore.Check(b.api.submit_feedback(b.ctx, s_Context, (uint*)words.GetUnsafeReadOnlyPtr(), (uint)words.Length, frameRendered), "submit_feedback");
            words.Dispose();
        }

        /// <summary>
        /// One update per rendered frame, relative to <paramref name="renderOrigin"/>.
        /// Fills the arrays and sets <see cref="Pending"/>.
        /// </summary>
        internal static void Update(Vector3 renderOrigin)
        {
            // In Play mode the player frame: render requests (offline capture) need not
            // advance the rendered-frame count.
            int now = Application.isPlaying ? Time.frameCount : Time.renderedFrameCount;
            if (now == s_LastRendered) return;
            if (!VtSystem.TryGetBackend(out var b) || !EnsureContext(b)) return;
            s_LastRendered = now;
            foreach (var e in s_Entries)
            {
                if (!e.dirty) continue;
                DestroyTexture(e);
                CreateTexture(b, e);
            }
            // The page pass of the last update never ran, so its pages and table
            // writes are about to be overwritten: start over.
            if (Pending) Flush();
            // A render texture can lose its contents (device reset): start over.
            foreach (var p in s_Pools)
                foreach (var layer in p.layers)
                    if (!layer.IsCreated())
                    {
                        layer.Create();
                        Flush();
                    }

            ApplyQuality(b);

            var input = new AgesVtFrameInput
            {
                size = (uint)sizeof(AgesVtFrameInput),
                version = AgesVtH.AGES_VT_FRAME_INPUT_VERSION,
                frame = ++s_Frame,
            };
            input.render_origin[0] = renderOrigin.x;
            input.render_origin[1] = renderOrigin.y;
            input.render_origin[2] = renderOrigin.z;
            RenderOrigin = renderOrigin;
            bool editor = !Application.isPlaying;
            if (editor) input.flags |= AgesVtH.AGES_VT_FRAME_EDITOR_BUDGETS;
#if UNITY_EDITOR
            if (UnityEditor.ShaderUtil.anythingCompiling) input.flags |= AgesVtH.AGES_VT_FRAME_PRODUCER_NOT_READY;
#endif
            var output = new AgesVtFrameOutput
            {
                size = (uint)sizeof(AgesVtFrameOutput),
                version = AgesVtH.AGES_VT_FRAME_OUTPUT_VERSION,
                pages = (AgesVtPage*)Pages.GetUnsafePtr(),
                writes = (AgesVtTableWrite*)Writes.GetUnsafePtr(),
                ranges = (AgesVtTableRange*)Ranges.GetUnsafePtr(),
                constants = (AgesVtGpuTexture*)Constants.GetUnsafePtr(),
                page_capacity = (uint)(editor ? MaxPagesEditor : MaxPages),
                write_capacity = MaxWrites,
                range_capacity = MaxRanges,
                constant_capacity = MaxTextures,
            };
            AgesCore.Check(b.api.update(b.ctx, s_Context, &input, &output), "update");
            Output = output;
            Pending = true;
        }

        // Every update, so that edits to the asset take effect at once.
        static void ApplyQuality(in VtBackend b)
        {
            var quality = new AgesVtQuality { size = (uint)sizeof(AgesVtQuality), version = AgesVtH.AGES_VT_QUALITY_VERSION };
            AgesCore.Check(b.api.default_quality(b.ctx, &quality), "default_quality");
            if (Quality != null) Quality.Apply(ref quality);
            AgesCore.Check(b.api.set_quality(b.ctx, s_Context, &quality), "set_quality");
        }

        /// <summary>Pages the renderer could not draw.</summary>
        internal static void Discard(int count)
        {
            if (count == 0 || s_Context.id == 0 || !VtSystem.TryGetBackend(out var b)) return;
            AgesCore.Check(b.api.pages_discard(b.ctx, s_Context, (ulong*)Discarded.GetUnsafeReadOnlyPtr(), (uint)count), "pages_discard");
        }

        internal static Entry EntryOfTexture(ulong texture)
        {
            foreach (var e in s_Entries)
                if (e.handle.id == texture) return e;
            return null;
        }

        /// <summary>The volume surfaces sample: highest sample priority, then registration order.</summary>
        internal static Entry Primary()
        {
            Entry best = null;
            foreach (var e in s_Entries)
                if (e.live && (best == null || e.volume.samplePriority > best.volume.samplePriority)) best = e;
            return best;
        }
    }
}
