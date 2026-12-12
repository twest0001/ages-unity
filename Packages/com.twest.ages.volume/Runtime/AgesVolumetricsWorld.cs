// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Volumetrics
{
    /// <summary>
    /// The native world and its GPU resources: one atlas pool per format pair, the page
    /// buffer, and the per-frame streaming loop in the order of DESIGN section 5.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesVolumetricsWorld : IDisposable, IHotSwapParticipant
    {
        const int PageEntries = 1 << 22;
        const int MaxInstances = 256;
        const int MaxRequests = 2048; // above the cinematic preset's 512 so a streaming budget scale fits
        const int PageBatch = 65536;
        const int Stored = (int)AgesVolumeH.AGES_VOLUME_TILE_STORED;
        const int StoredVoxels = Stored * Stored * Stored;

        static AgesVolumetricsWorld s_Instance;
        /// <summary>Created on first use; null when the library or compute support is missing.</summary>
        public static AgesVolumetricsWorld Instance
        {
            get
            {
                if (s_Instance == null && SystemInfo.supportsComputeShaders && VolumeSystem.TryGetBackend(out var b))
                {
                    var upload = Resources.Load<ComputeShader>("AgesVolumeUpload");
                    if (upload == null) return null;
                    s_Instance = new AgesVolumetricsWorld(b, upload);
                }
                return s_Instance;
            }
        }
        public static AgesVolumetricsWorld Existing => s_Instance;

        public sealed class Pool
        {
            public AgesVolumePool handle;
            public RenderTexture atlasA, atlasB;
            public AgesVolumeAssetInfo format;
        }

        struct Live { public AgesVolumeInstance handle; public ulong asset; }

        [RefreshedOnSwap("OnSwapped, BuildFrame and TryGetStats take the current backend")] VolumeBackend m_Backend;
        AgesVolumeWorld m_World;
        readonly ComputeShader m_Upload;
        readonly List<Pool> m_Pools = new List<Pool>();
        readonly Dictionary<ulong, AgesSparseVolumeAsset> m_Assets = new Dictionary<ulong, AgesSparseVolumeAsset>();
        readonly Dictionary<AgesSparseVolume, Live> m_Instances = new Dictionary<AgesSparseVolume, Live>();
        readonly Dictionary<Camera, AgesVolumeView> m_Views = new Dictionary<Camera, AgesVolumeView>();
        readonly List<AgesSparseVolume> m_Gone = new List<AgesSparseVolume>();
        int m_Frame = -1;
        readonly HashSet<Camera> m_Seen = new HashSet<Camera>();
        /// <summary>Counts world updates: one per engine frame, or one per render when a camera renders again within a frame (batch and offline renders).</summary>
        public uint FrameIndex { get; private set; }

        public readonly GraphicsBuffer PageBuffer, InstanceBuffer, LightBuffer, ViewBuffer;
        readonly GraphicsBuffer m_Updates, m_Tile;
        NativeArray<AgesVolumeGpuInstance> m_Records;
        NativeArray<AgesVolumeGpuLight> m_Lights;
        NativeArray<AgesVolumeGpuCacheUpdate> m_CacheUpdates;
        NativeArray<AgesVolumeLoadRequest> m_Requests;
        NativeArray<AgesVolumePageUpdate> m_PageUpdates;
        NativeArray<Vector4> m_TileData;

        public IReadOnlyList<Pool> Pools => m_Pools;
        public AgesVolumeFrameOutput LastOutput { get; private set; }
        /// <summary>The constant block of the last BuildFrame.</summary>
        public AgesVolumeGpuView LastView { get; private set; }
        public AgesVolumeGpuCacheUpdate CacheUpdate(int i) => m_CacheUpdates[i];
        public int CacheUpdateSlices(int i) => (int)(m_CacheUpdates[i].slice_end - m_CacheUpdates[i].slice_begin);

        AgesVolumetricsWorld(VolumeBackend backend, ComputeShader upload)
        {
            m_Backend = backend;
            m_Upload = upload;
            var desc = new AgesVolumeWorldDesc
            {
                size = (uint)sizeof(AgesVolumeWorldDesc),
                version = AgesVolumeH.AGES_VOLUME_WORLD_DESC_VERSION,
                max_instances = MaxInstances,
                max_pools = AgesVolumeH.AGES_VOLUME_MAX_POOLS,
                page_buffer_entries = PageEntries,
            };
            AgesVolumeWorld world;
            AgesCore.Check(m_Backend.api.world_create(m_Backend.ctx, &desc, &world), "world_create");
            m_World = world;

            PageBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, PageEntries, 4);
            PageBuffer.SetData(new uint[PageEntries]);
            InstanceBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxInstances, sizeof(AgesVolumeGpuInstance));
            LightBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured,
                (int)AgesVolumeH.AGES_VOLUME_MAX_LOCAL_LIGHTS + 1, sizeof(AgesVolumeGpuLight));
            ViewBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesVolumeGpuView));
            m_Updates = new GraphicsBuffer(GraphicsBuffer.Target.Structured, PageBatch, sizeof(AgesVolumePageUpdate));
            m_Tile = new GraphicsBuffer(GraphicsBuffer.Target.Structured, StoredVoxels, 16);
            m_Records = new NativeArray<AgesVolumeGpuInstance>(MaxInstances, Allocator.Persistent);
            m_Lights = new NativeArray<AgesVolumeGpuLight>(LightBuffer.count, Allocator.Persistent);
            m_CacheUpdates = new NativeArray<AgesVolumeGpuCacheUpdate>(MaxInstances, Allocator.Persistent);
            m_Requests = new NativeArray<AgesVolumeLoadRequest>(MaxRequests, Allocator.Persistent);
            m_PageUpdates = new NativeArray<AgesVolumePageUpdate>(PageBatch, Allocator.Persistent);
            m_TileData = new NativeArray<Vector4>(StoredVoxels, Allocator.Persistent);
            HotSwap.Add(this);
            Application.quitting += DisposeInstance;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += DisposeInstance;
#endif
        }

        static void DisposeInstance() => s_Instance?.Dispose();

        int m_Preset = -1;
        float m_Budget = 1f;

        /// <summary>Applies one of the library's quality presets; cheap when unchanged.</summary>
        public void SetQualityPreset(AgesVolumeQualityPreset preset, float budgetScale = 1f)
        {
            if ((m_Preset == (int)preset && Mathf.Approximately(m_Budget, budgetScale)) || !VolumeSystem.TryGetBackend(out var b)) return;
            var q = new AgesVolumeQuality
            {
                size = (uint)sizeof(AgesVolumeQuality), version = AgesVolumeH.AGES_VOLUME_QUALITY_VERSION,
            };
            AgesCore.Check(b.api.quality_preset(b.ctx, (int)preset, &q), "quality_preset");
            q.max_requests_per_frame = (uint)Mathf.Min(MaxRequests, q.max_requests_per_frame * Mathf.Max(1f, budgetScale));
            q.max_pending_bytes = (ulong)(q.max_pending_bytes * (double)Mathf.Max(1f, budgetScale));
            AgesCore.Check(b.api.world_set_quality(b.ctx, m_World, &q), "world_set_quality");
            m_Preset = (int)preset;
            m_Budget = budgetScale;
        }

        // ---- assets, pools, instances ------------------------------------------

        bool Register(AgesSparseVolumeAsset asset)
        {
            if (m_Assets.ContainsKey(asset.AssetId)) return true;
            var bytes = asset.Native;
            if (!bytes.IsCreated) return false;
            var view = new AgesCview { data = bytes.GetUnsafeReadOnlyPtr(), count = (ulong)bytes.Length, stride = 1 };
            if (m_Backend.api.asset_register(m_Backend.ctx, asset.AssetId, &view) != AgesAbiH.AGES_OK) return false;
            var info = new AgesVolumeAssetInfo
            {
                size = (uint)sizeof(AgesVolumeAssetInfo), version = AgesVolumeH.AGES_VOLUME_ASSET_INFO_VERSION,
            };
            if (m_Backend.api.asset_info(m_Backend.ctx, asset.AssetId, &info) != AgesAbiH.AGES_OK) return false;
            if (!EnsurePool(info)) return false;
            m_Assets[asset.AssetId] = asset;
            return true;
        }

        static GraphicsFormat Format(int format, uint channels)
        {
            int c = channels == 3 ? 4 : (int)channels; // three-channel formats cannot be written
            if (format == AgesVolumeH.AGES_VOLUME_FORMAT_UNORM8)
                return c == 1 ? GraphicsFormat.R8_UNorm : c == 2 ? GraphicsFormat.R8G8_UNorm : GraphicsFormat.R8G8B8A8_UNorm;
            if (format == AgesVolumeH.AGES_VOLUME_FORMAT_FLOAT16)
                return c == 1 ? GraphicsFormat.R16_SFloat : c == 2 ? GraphicsFormat.R16G16_SFloat : GraphicsFormat.R16G16B16A16_SFloat;
            return c == 1 ? GraphicsFormat.R32_SFloat : c == 2 ? GraphicsFormat.R32G32_SFloat : GraphicsFormat.R32G32B32A32_SFloat;
        }

        static RenderTexture Atlas(AgesVolumePoolInfo info, int format, uint channels, string name)
        {
            var d = new RenderTextureDescriptor((int)info.texture_voxels[0], (int)info.texture_voxels[1])
            {
                dimension = TextureDimension.Tex3D,
                volumeDepth = (int)info.texture_voxels[2],
                graphicsFormat = Format(format, channels),
                enableRandomWrite = true,
                msaaSamples = 1,
            };
            var rt = new RenderTexture(d) { name = name, filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp };
            rt.Create();
            return rt;
        }

        bool EnsurePool(in AgesVolumeAssetInfo a)
        {
            foreach (var p in m_Pools)
                if (p.format.format_a == a.format_a && p.format.format_b == a.format_b &&
                    p.format.channels_a == a.channels_a && p.format.channels_b == a.channels_b)
                    return true;
            var desc = new AgesVolumePoolDesc
            {
                size = (uint)sizeof(AgesVolumePoolDesc), version = AgesVolumeH.AGES_VOLUME_POOL_DESC_VERSION,
                format_a = a.format_a, format_b = a.format_b, channels_a = a.channels_a, channels_b = a.channels_b,
            };
            desc.tiles[0] = 16; desc.tiles[1] = 16; desc.tiles[2] = 16; // 288^3 texels, 4096 tiles
            AgesVolumePool handle;
            if (m_Backend.api.pool_create(m_Backend.ctx, m_World, &desc, &handle) != AgesAbiH.AGES_OK) return false;
            var info = new AgesVolumePoolInfo
            {
                size = (uint)sizeof(AgesVolumePoolInfo), version = AgesVolumeH.AGES_VOLUME_POOL_INFO_VERSION,
            };
            AgesCore.Check(m_Backend.api.pool_info(m_Backend.ctx, m_World, handle, &info), "pool_info");
            m_Pools.Add(new Pool
            {
                handle = handle,
                format = a,
                atlasA = Atlas(info, a.format_a, a.channels_a, "AgesVolumeAtlasA"),
                atlasB = a.channels_b > 0 ? Atlas(info, a.format_b, a.channels_b, "AgesVolumeAtlasB") : null,
            });
            return true;
        }

        void SyncInstances()
        {
            m_Gone.Clear();
            foreach (var kv in m_Instances)
                if (kv.Key == null || !kv.Key.isActiveAndEnabled || kv.Key.asset == null || kv.Key.asset.AssetId != kv.Value.asset)
                    m_Gone.Add(kv.Key);
            foreach (var c in m_Gone)
            {
                m_Backend.api.instance_destroy(m_Backend.ctx, m_World, m_Instances[c].handle);
                m_Instances.Remove(c);
            }

            foreach (var c in AgesSparseVolume.Active)
            {
                if (c.asset == null || !c.asset.IsCooked || !Register(c.asset)) continue;
                var desc = c.ToNative();
                if (m_Instances.TryGetValue(c, out var live))
                {
                    var h = live.handle;
                    m_Backend.api.instances_update(m_Backend.ctx, m_World, &h, &desc, 1);
                }
                else
                {
                    AgesVolumeInstance h;
                    if (m_Backend.api.instance_create(m_Backend.ctx, m_World, &desc, &h) == AgesAbiH.AGES_OK)
                        m_Instances[c] = new Live { handle = h, asset = c.asset.AssetId };
                }
            }
        }

        // ---- streaming ----------------------------------------------------------

        void ApplyPageUpdates(CommandBuffer cmd)
        {
            int kernel = m_Upload.FindKernel("AgesVolumePageScatter");
            uint remaining;
            do
            {
                uint count, left;
                var view = AgesCore.View(m_PageUpdates);
                AgesCore.Check(m_Backend.api.collect_page_updates(m_Backend.ctx, m_World, &view, &count, &left),
                    "collect_page_updates");
                remaining = left;
                if (count == 0) break;
                // Immediate: the buffer is reused for the next batch.
                m_Updates.SetData(m_PageUpdates, 0, 0, (int)count);
                m_Upload.SetBuffer(kernel, "_Updates", m_Updates);
                m_Upload.SetBuffer(kernel, "_Pages", PageBuffer);
                m_Upload.SetInt("_Count", (int)count);
                m_Upload.Dispatch(kernel, ((int)count + 63) / 64, 1, 1);
            }
            while (remaining > 0);
        }

        static void Decode(byte* src, int format, uint channels, NativeArray<Vector4> dst)
        {
            int stride = (int)channels * (format == AgesVolumeH.AGES_VOLUME_FORMAT_UNORM8 ? 1
                : format == AgesVolumeH.AGES_VOLUME_FORMAT_FLOAT16 ? 2 : 4);
            for (int i = 0; i < dst.Length; i++)
            {
                byte* v = src + (long)i * stride;
                var o = Vector4.zero;
                for (int c = 0; c < channels; c++)
                    o[c] = format == AgesVolumeH.AGES_VOLUME_FORMAT_UNORM8 ? v[c] / 255f
                        : format == AgesVolumeH.AGES_VOLUME_FORMAT_FLOAT16 ? Mathf.HalfToFloat(((ushort*)v)[c])
                        : ((float*)v)[c];
                dst[i] = o;
            }
        }

        void UploadTile(RenderTexture atlas, byte* src, int format, uint channels, AgesVolumeLoadRequest q)
        {
            Decode(src, format, channels, m_TileData);
            m_Tile.SetData(m_TileData);
            int kernel = m_Upload.FindKernel("AgesVolumeTileUpload");
            m_Upload.SetBuffer(kernel, "_Tile", m_Tile);
            m_Upload.SetTexture(kernel, "_Atlas", atlas);
            m_Upload.SetInts("_Origin", (int)q.slot[0] * Stored, (int)q.slot[1] * Stored, (int)q.slot[2] * Stored);
            m_Upload.Dispatch(kernel, (Stored + 3) / 4, (Stored + 3) / 4, (Stored + 3) / 4);
        }

        void Stream(CommandBuffer cmd)
        {
            var view = AgesCore.View(m_Requests);
            uint count;
            int r = m_Backend.api.stream_update(m_Backend.ctx, m_World, &view, &count);
            if (r != AgesAbiH.AGES_OK) Debug.LogWarning($"[ages:volume] streaming: {AgesCore.ResultName(r)}");
            ApplyPageUpdates(cmd); // removals reach the GPU before their slots are written again

            var results = stackalloc AgesVolumeLoadResult[MaxRequests];
            for (int i = 0; i < count; i++)
            {
                var q = m_Requests[i];
                results[i] = new AgesVolumeLoadResult { request_id = q.request_id, status = AgesAbiH.AGES_ERR_NOT_FOUND };
                var pool = m_Pools.Find(p => p.handle.id == q.pool.id);
                if (pool == null || !m_Assets.TryGetValue(q.asset_id, out var asset) || asset == null) continue;
                var bytes = asset.Native;
                if (q.file_offset + q.bytes_a + q.bytes_b > (ulong)bytes.Length) continue;
                byte* src = (byte*)bytes.GetUnsafeReadOnlyPtr() + q.file_offset;
                UploadTile(pool.atlasA, src, pool.format.format_a, pool.format.channels_a, q);
                if (pool.atlasB != null)
                    UploadTile(pool.atlasB, src + q.bytes_a, pool.format.format_b, pool.format.channels_b, q);
                results[i].status = AgesAbiH.AGES_OK;
            }
            if (count > 0)
                AgesCore.Check(m_Backend.api.stream_complete(m_Backend.ctx, m_World, results, count), "stream_complete");
            ApplyPageUpdates(cmd);
        }

        // ---- per camera ---------------------------------------------------------

        /// <summary>Main thread, once per camera per frame, before its passes are recorded.</summary>
        public bool BuildFrame(Camera camera, ref AgesVolumeFrameInput input, NativeArray<AgesVolumeLight> lights,
            out AgesVolumeFrameOutput output)
        {
            output = default;
            if (!VolumeSystem.TryGetBackend(out var backend)) return false;
            m_Backend = backend;

            if (m_Frame != Time.frameCount || m_Seen.Contains(camera))
            {
                m_Frame = Time.frameCount;
                m_Seen.Clear();
                FrameIndex++;
                SyncInstances();
                Stream(null);
            }
            m_Seen.Add(camera);
            input.frame_index = FrameIndex;
            if (m_Instances.Count == 0) return false;

            if (!m_Views.TryGetValue(camera, out var view))
            {
                var vd = new AgesVolumeViewDesc
                {
                    size = (uint)sizeof(AgesVolumeViewDesc), version = AgesVolumeH.AGES_VOLUME_VIEW_DESC_VERSION,
                };
                if (m_Backend.api.view_create(m_Backend.ctx, m_World, &vd, &view) != AgesAbiH.AGES_OK) return false;
                m_Views[camera] = view;
            }

            input.lights = AgesCore.ReadView(lights);
            var o = new AgesVolumeFrameOutput
            {
                size = (uint)sizeof(AgesVolumeFrameOutput), version = AgesVolumeH.AGES_VOLUME_FRAME_OUTPUT_VERSION,
            };
            AgesVolumeGpuView gpuView;
            var instances = AgesCore.View(m_Records);
            var gpuLights = AgesCore.View(m_Lights);
            var cache = AgesCore.View(m_CacheUpdates);
            fixed (AgesVolumeFrameInput* i = &input)
            {
                int r = m_Backend.api.view_build_frame(m_Backend.ctx, m_World, view, i, &o, &gpuView, &instances,
                    &gpuLights, &cache);
                if (r != AgesAbiH.AGES_OK) return false;
            }
            ApplyPageUpdates(null); // ranges reserved by this frame's records

            var one = new NativeArray<AgesVolumeGpuView>(1, Allocator.Temp);
            one[0] = gpuView;
            ViewBuffer.SetData(one);
            one.Dispose();
            if (o.instance_count > 0) InstanceBuffer.SetData(m_Records, 0, 0, (int)o.instance_count);
            if (o.light_count > 0) LightBuffer.SetData(m_Lights, 0, 0, (int)o.light_count);
            LastOutput = output = o;
            LastView = gpuView;
            return o.instance_count > 0;
        }

        /// <summary>Pool of the i-th record of the last BuildFrame (mapping.y).</summary>
        public Pool PoolOf(int record)
        {
            int pool = (int)m_Records[record].mapping.y;
            foreach (var p in m_Pools)
                if ((int)(uint)(p.handle.id & 0xFFFFFFFFu) - 1 == pool)
                    return p;
            return null;
        }

        public bool TryGetStats(out AgesVolumeStats stats)
        {
            var s = new AgesVolumeStats
            {
                size = (uint)sizeof(AgesVolumeStats), version = AgesVolumeH.AGES_VOLUME_STATS_VERSION,
            };
            // Always the current library: a swap unloads the old one, and a stale table would call freed code.
            if (!VolumeSystem.TryGetBackend(out var current)) { stats = s; return false; }
            m_Backend = current;
            bool ok = m_Backend.api.stats(m_Backend.ctx, m_World, &s) == AgesAbiH.AGES_OK;
            stats = s;
            return ok;
        }

        // ---- hot swap -------------------------------------------------------------

        public string SystemName => VolumeSystem.Name;

        public bool ReRegisterAssets(void* ctx, void* api)
        {
            var table = (AgesVolumeApi*)api;
            foreach (var kv in m_Assets)
            {
                if (kv.Value == null) continue;
                var bytes = kv.Value.Native;
                var view = new AgesCview { data = bytes.GetUnsafeReadOnlyPtr(), count = (ulong)bytes.Length, stride = 1 };
                if (table->asset_register(ctx, kv.Key, &view) != AgesAbiH.AGES_OK) return false;
            }
            return true;
        }

        public void OnSwapped(in AgesSwapReport report)
        {
            // The old library is unloaded: every later call must use the new function table.
            if (VolumeSystem.TryGetBackend(out var current)) m_Backend = current;
            // Atlases survive; the page buffer is rewritten by the next updates.
            PageBuffer.SetData(new uint[PageEntries]);
        }

        public void Dispose()
        {
            if (s_Instance != this) return;
            s_Instance = null;
            HotSwap.Remove(this);
            Application.quitting -= DisposeInstance;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= DisposeInstance;
#endif
            if (VolumeSystem.TryGetBackend(out var b))
            {
                b.api.world_destroy(b.ctx, m_World);
                foreach (var id in m_Assets.Keys) b.api.asset_unregister(b.ctx, id);
            }
            foreach (var p in m_Pools)
            {
                if (p.atlasA != null) p.atlasA.Release();
                if (p.atlasB != null) p.atlasB.Release();
            }
            PageBuffer.Dispose(); InstanceBuffer.Dispose(); LightBuffer.Dispose(); ViewBuffer.Dispose();
            m_Updates.Dispose(); m_Tile.Dispose();
            m_Records.Dispose(); m_Lights.Dispose(); m_CacheUpdates.Dispose();
            m_Requests.Dispose(); m_PageUpdates.Dispose(); m_TileData.Dispose();
        }
    }
}
