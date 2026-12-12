// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>
    /// Draws the water of the scene's Water Manager: picks the tiles each camera sees, keeps the wave
    /// data on the GPU and hands both to the water renderer feature. One per scene; it is added with
    /// the first ocean, lake or river from the GameObject menu.
    /// </summary>
    [AddComponentMenu("AGES/Water/Water Surface")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(-40)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // kept by OnEnable/OnDisable
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed unsafe class AgesWaterSurface : MonoBehaviour
    {
        public static AgesWaterSurface Active { get; private set; }

        [Header("Look")]
        [Tooltip("How the water is shaded. Empty uses the profile of the first water body, or the defaults.")]
        public AgesWaterMaterialProfile profile;

        [Header("Area")]
        [Tooltip("Cover all water bodies automatically. Turn off to set the area by hand.")]
        public bool autoArea = true;
        [Tooltip("Center of the area, when it is set by hand.")] public Vector3 areaCenter;
        [Min(1f), Tooltip("Half size of the area in meters, along the forward axis and the right axis, when set by hand.")]
        public Vector2 areaHalfSize = new Vector2(512f, 512f);
        [Min(16f), Tooltip("Largest half size, m, an automatic area may grow to. Water beyond it is left out.")]
        public float maxAutoHalfSize = 2048f;

        [Header("Tiles")]
        [Min(4f), Tooltip("Side of the smallest tile, m.")] public float tileSize = 24f;
        [Range(1, 8), Tooltip("Number of tile grid densities. More means finer water near the camera.")] public int lodCount = 5;
        [Min(1f), Tooltip("Distance of the first level change, m.")] public float lodScale = 48f;
        [Min(0f), Tooltip("Width of the ocean that continues beyond the area, m. 0 draws none.")] public float oceanSkirt = 4000f;
        [Tooltip("Resolution of the depth and flow map that fades waves in shallow water.")]
        public InfoResolution infoResolution = InfoResolution._256;

        public enum InfoResolution { _64 = 64, _128 = 128, _256 = 256, _512 = 512, _1024 = 1024 }

        /// <summary>What the pass needs to draw one camera.</summary>
        internal sealed class CameraFrame
        {
            public GraphicsBuffer tiles;
            public int tileCapacity;
            public int[] densityFirst = new int[16];
            public int[] densityCount = new int[16];
            public int lastFrame;
            public NativeArray<AgesWaterTile> selection;
        }

        AgesWaterManager m_Manager;
        int m_BuiltCounter = -1;
        int m_BuiltSettings;
        float m_NextBuildTime;
        int m_BodyCount, m_WaveCount;
        AgesWaterGpuBody[] m_Bodies = new AgesWaterGpuBody[1];
        AgesWaterGpuWave[] m_Waves = new AgesWaterGpuWave[1];
        double[] m_Omega = new double[1];
        GraphicsBuffer m_BodyBuffer, m_WaveBuffer, m_LookBuffer;
        Vector4[] m_Looks = new Vector4[AgesWaterLook.Stride];
        readonly List<AgesWaterVolume> m_LookVolumes = new List<AgesWaterVolume>();
        Texture2D m_Info;
        Vector4 m_InfoRect;
        Vector3 m_ZoneCenter;
        Vector2 m_ZoneHalf;
        bool m_HasSurface;
        int m_WaveUpdateFrame = -1;
        readonly Dictionary<EntityId, CameraFrame> m_Cameras = new Dictionary<EntityId, CameraFrame>();
        readonly Plane[] m_Planes = new Plane[6];

        public int BodyCount => m_BodyCount;
        public int WaveCount => m_WaveCount;
        /// <summary>The area the surface covers, after the last build.</summary>
        public Bounds Area => new Bounds(m_ZoneCenter, new Vector3(m_ZoneHalf.y * 2f, 1f, m_ZoneHalf.x * 2f));
        /// <summary>Tiles chosen for the last camera drawn.</summary>
        public int LastTileCount { get; private set; }

        internal GraphicsBuffer WaveBuffer => m_WaveBuffer;
        internal GraphicsBuffer BodyBuffer => m_BodyBuffer;
        /// <summary>One look per body (<see cref="AgesWaterLook.Stride"/> float4 each), by native body index.</summary>
        internal GraphicsBuffer LookBuffer => m_LookBuffer;
        internal Texture2D Info => m_Info;
        internal Vector4 InfoRect => m_InfoRect;
        internal int DensityCount => Mathf.Clamp(lodCount, 1, 12);

        void OnEnable() => Active = this;

        void OnDisable()
        {
            if (Active == this) Active = null;
            Release();
        }

        void Release()
        {
            m_BodyBuffer?.Release(); m_BodyBuffer = null;
            m_WaveBuffer?.Release(); m_WaveBuffer = null;
            m_LookBuffer?.Release(); m_LookBuffer = null;
            m_LookVolumes.Clear();
            foreach (var frame in m_Cameras.Values)
            {
                frame.tiles?.Release();
                if (frame.selection.IsCreated) frame.selection.Dispose();
            }
            m_Cameras.Clear();
            if (m_Info != null) Destroy(m_Info);
            m_Info = null;
            m_BuiltCounter = -1;
            m_HasSurface = false;
        }

        /// <summary>The profile used by bodies that have none of their own: the surface's, else the defaults.</summary>
        public AgesWaterMaterialProfile EffectiveProfile => profile != null ? profile : AgesWaterMaterialProfile.Default;

        /// <summary>The profile of one body: its own, else <see cref="EffectiveProfile"/>.</summary>
        public AgesWaterMaterialProfile ProfileOf(AgesWaterVolume volume) =>
            volume != null && volume.materialProfile is AgesWaterMaterialProfile p && p != null ? p : EffectiveProfile;

        /// <summary>Packs the look of every body into the buffer the shader reads (body index order).</summary>
        void UpdateLooks()
        {
            int count = Mathf.Max(m_BodyCount, 1);
            if (m_Looks.Length < count * AgesWaterLook.Stride) m_Looks = new Vector4[count * AgesWaterLook.Stride];
            for (int i = 0; i < count; ++i)
            {
                var volume = i < m_LookVolumes.Count ? m_LookVolumes[i] : null;
                AgesWaterLook.Pack(ProfileOf(volume), volume != null ? volume.lookOverrides : AgesWaterLookOverrides.None, m_Looks, i);
            }
            Ensure(ref m_LookBuffer, m_Looks.Length, sizeof(Vector4));
            m_LookBuffer.SetData(m_Looks, 0, 0, count * AgesWaterLook.Stride);
        }

        void MapLookVolumes(ref AgesWaterApi api, void* ctx, AgesWaterWorld world)
        {
            m_LookVolumes.Clear();
            foreach (var volume in AgesWaterVolume.Active)
            {
                if (volume == null || volume.Body.id == 0) continue;
                var info = new AgesWaterBodyInfo { size = (uint)sizeof(AgesWaterBodyInfo), version = AgesWaterH.AGES_WATER_BODY_INFO_VERSION };
                if (api.body_info(ctx, world, volume.Body, &info) != AgesAbiH.AGES_OK) continue;
                while (m_LookVolumes.Count <= info.body_index) m_LookVolumes.Add(null);
                m_LookVolumes[(int)info.body_index] = volume;
            }
        }

        int SettingsHash() => HashCode.Combine(autoArea, areaCenter, areaHalfSize, tileSize, lodCount, lodScale, oceanSkirt, (int)infoResolution) ^ maxAutoHalfSize.GetHashCode();

        /// <summary>
        /// Brings the surface up to date and selects the tiles for a camera. False when there is
        /// nothing to draw: no manager, no library, or no water.
        /// </summary>
        internal bool Prepare(Camera camera, out CameraFrame frame)
        {
            frame = null;
            m_Manager = AgesWaterManager.Instance;
            if (m_Manager == null || !m_Manager.IsReady || !m_Manager.Handle.IsAttached) return false;
            int settings = SettingsHash();
            if ((m_BuiltCounter != m_Manager.ChangeCounter || m_BuiltSettings != settings) && Time.unscaledTime >= m_NextBuildTime)
            {
                Rebuild();
                m_BuiltSettings = settings;
            }
            if (!m_HasSurface || m_BodyCount == 0) return false;
            UpdateWaves();
            UpdateLooks();
            return Select(camera, out frame);
        }

        // ---- build -----------------------------------------------------------------

        void Rebuild()
        {
            m_NextBuildTime = Time.unscaledTime + 0.2f; // bodies that move every frame do not rebuild every frame
            m_BuiltCounter = m_Manager.ChangeCounter;
            var handle = m_Manager.Handle;
            handle.Complete(); // MAIN calls follow
            ref var api = ref handle.Api;
            var ctx = handle.Context;
            var world = m_Manager.World;

            ComputeZone(ref api, ctx, world, out m_ZoneCenter, out m_ZoneHalf);
            var desc = new AgesWaterSurfaceDesc
            {
                size = (uint)sizeof(AgesWaterSurfaceDesc), version = AgesWaterH.AGES_WATER_SURFACE_DESC_VERSION,
                center = WaterSystem.V(m_ZoneCenter),
                half_extent_forward = m_ZoneHalf.x, half_extent_right = m_ZoneHalf.y,
                tile_size = tileSize, lod_count = (uint)DensityCount, lod_scale = lodScale, far_extent = oceanSkirt,
            };
            m_HasSurface = api.surface_build(ctx, world, &desc) == AgesAbiH.AGES_OK;
            ReadGpuData(ref api, ctx, world);
            MapLookVolumes(ref api, ctx, world);
            BakeInfo(ref api, ctx, world);
        }

        void ComputeZone(ref AgesWaterApi api, void* ctx, AgesWaterWorld world, out Vector3 center, out Vector2 half)
        {
            if (!autoArea)
            {
                center = areaCenter;
                half = areaHalfSize;
                return;
            }
            Vector3 min = new Vector3(float.MaxValue, float.MaxValue, float.MaxValue), max = -min;
            foreach (var volume in AgesWaterVolume.Active)
            {
                if (volume == null || volume.Body.id == 0) continue;
                var info = new AgesWaterBodyInfo { size = (uint)sizeof(AgesWaterBodyInfo), version = AgesWaterH.AGES_WATER_BODY_INFO_VERSION };
                if (api.body_info(ctx, world, volume.Body, &info) != AgesAbiH.AGES_OK) continue;
                min = Vector3.Min(min, WaterSystem.V(info.bounds_min));
                max = Vector3.Max(max, WaterSystem.V(info.bounds_max));
            }
            if (min.x > max.x)
            {
                center = Vector3.zero;
                half = new Vector2(tileSize, tileSize);
                return;
            }
            // A square of whole tiles around the bounds, at least two tiles wide.
            center = (min + max) * 0.5f;
            center.y = 0f;
            float f = Mathf.Max((max.z - min.z) * 0.5f, tileSize), r = Mathf.Max((max.x - min.x) * 0.5f, tileSize);
            half = new Vector2(Mathf.Min(f, maxAutoHalfSize), Mathf.Min(r, maxAutoHalfSize));
        }

        void ReadGpuData(ref AgesWaterApi api, void* ctx, AgesWaterWorld world)
        {
            uint bodies = 0, waves = 0;
            api.gpu_data(ctx, world, null, 0, &bodies, null, 0, &waves); // BUFFER_TOO_SMALL: the counts
            m_BodyCount = (int)bodies;
            m_WaveCount = (int)waves;
            if (m_Bodies.Length < bodies) m_Bodies = new AgesWaterGpuBody[Mathf.NextPowerOfTwo((int)bodies)];
            if (m_Waves.Length < waves)
            {
                m_Waves = new AgesWaterGpuWave[Mathf.NextPowerOfTwo((int)Math.Max(waves, 1))];
                m_Omega = new double[m_Waves.Length];
            }
            if (bodies > 0)
                fixed (AgesWaterGpuBody* b = m_Bodies)
                fixed (AgesWaterGpuWave* w = m_Waves)
                {
                    if (api.gpu_data(ctx, world, b, bodies, &bodies, w, (uint)m_Waves.Length, &waves) != AgesAbiH.AGES_OK)
                        m_BodyCount = m_WaveCount = 0;
                }
            for (int i = 0; i < m_WaveCount; ++i) m_Omega[i] = m_Waves[i].angular_speed;

            Ensure(ref m_BodyBuffer, Mathf.Max(m_Bodies.Length, 1), sizeof(AgesWaterGpuBody));
            Ensure(ref m_WaveBuffer, Mathf.Max(m_Waves.Length, 1), sizeof(AgesWaterGpuWave));
            m_BodyBuffer.SetData(m_Bodies, 0, 0, Mathf.Max(m_BodyCount, 0));
            m_WaveUpdateFrame = -1;
        }

        static void Ensure(ref GraphicsBuffer buffer, int count, int stride)
        {
            if (buffer != null && buffer.count >= count && buffer.stride == stride) return;
            buffer?.Release();
            buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, stride);
        }

        /// <summary>
        /// The phase of each wave, reduced modulo 2 pi in double precision on the CPU as the
        /// native queries do, goes in the padding slot; the shader adds nothing to it.
        /// </summary>
        void UpdateWaves()
        {
            if (m_WaveUpdateFrame == Time.frameCount) return;
            m_WaveUpdateFrame = Time.frameCount;
            double time = m_Manager.WaveTime;
            for (int i = 0; i < m_WaveCount; ++i)
                m_Waves[i]._pad0 = (float)Math.IEEERemainder(m_Omega[i] * time, 2.0 * Math.PI);
            if (m_WaveCount > 0) m_WaveBuffer.SetData(m_Waves, 0, 0, m_WaveCount);
        }

        void BakeInfo(ref AgesWaterApi api, void* ctx, AgesWaterWorld world)
        {
            int n = (int)infoResolution;
            float extent = Mathf.Max(m_ZoneHalf.x, m_ZoneHalf.y) * 2f;
            float texel = extent / n;
            // Texel (x, y): x along right (world x), y along forward (world z).
            var corner = new Vector3(m_ZoneCenter.x - extent * 0.5f, 0f, m_ZoneCenter.z - extent * 0.5f);
            var desc = new AgesWaterInfoDesc
            {
                size = (uint)sizeof(AgesWaterInfoDesc), version = AgesWaterH.AGES_WATER_INFO_DESC_VERSION,
                corner = WaterSystem.V(corner), texel_size = texel, width = (uint)n, height = (uint)n,
            };
            var texels = new NativeArray<AgesWaterInfoTexel>(n * n, Allocator.Temp, NativeArrayOptions.UninitializedMemory);
            var colors = new NativeArray<Color>(n * n, Allocator.Temp, NativeArrayOptions.UninitializedMemory);
            try
            {
                if (api.info_bake_range(ctx, world, &desc, 0, (uint)(n * n), (AgesWaterInfoTexel*)texels.GetUnsafePtr()) != AgesAbiH.AGES_OK)
                {
                    for (int i = 0; i < colors.Length; ++i) colors[i] = new Color(0, 0, 0, 0);
                }
                else
                {
                    for (int i = 0; i < colors.Length; ++i)
                    {
                        var t = texels[i];
                        // No water: depth 0, so waves fade out; flow is forward, then right.
                        colors[i] = t.body_index < 0 ? new Color(0, 0, 0, 0) : new Color(t.surface_height, t.depth, t.flow_forward, t.flow_right);
                    }
                }
                if (m_Info == null || m_Info.width != n)
                {
                    if (m_Info != null) Destroy(m_Info);
                    m_Info = new Texture2D(n, n, TextureFormat.RGBAFloat, false, true)
                    {
                        name = "AGES Water Info", wrapMode = TextureWrapMode.Clamp, filterMode = FilterMode.Bilinear,
                        hideFlags = HideFlags.HideAndDontSave,
                    };
                }
                m_Info.SetPixelData(colors, 0);
                m_Info.Apply(false, false);
            }
            finally
            {
                texels.Dispose();
                colors.Dispose();
            }
            m_InfoRect = new Vector4(corner.x, corner.z, 1f / extent, 1f / extent);
        }

        // ---- per camera ------------------------------------------------------------

        bool Select(Camera camera, out CameraFrame frame)
        {
            var handle = m_Manager.Handle;
            ref var api = ref handle.Api;
            var ctx = handle.Context;
            var id = camera.GetEntityId();
            if (!m_Cameras.TryGetValue(id, out frame))
            {
                frame = new CameraFrame();
                m_Cameras[id] = frame;
            }
            frame.lastFrame = Time.frameCount;
            if (m_Cameras.Count > 8) DropStaleCameras(id);

            GeometryUtility.CalculateFrustumPlanes(camera, m_Planes);
            var p = new AgesWaterSelectParams
            {
                size = (uint)sizeof(AgesWaterSelectParams), version = AgesWaterH.AGES_WATER_SELECT_PARAMS_VERSION,
                camera = WaterSystem.V(camera.transform.position), plane_count = 6,
            };
            for (int i = 0; i < 6; ++i)
            {
                p.planes[i * 4 + 0] = m_Planes[i].normal.x;
                p.planes[i * 4 + 1] = m_Planes[i].normal.y;
                p.planes[i * 4 + 2] = m_Planes[i].normal.z;
                p.planes[i * 4 + 3] = m_Planes[i].distance;
            }

            if (!frame.selection.IsCreated) frame.selection = new NativeArray<AgesWaterTile>(256, Allocator.Persistent);
            uint count = 0;
            int result = api.surface_select(ctx, m_Manager.World, &p, (AgesWaterTile*)frame.selection.GetUnsafePtr(), (uint)frame.selection.Length, &count);
            if (result == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                frame.selection.Dispose();
                frame.selection = new NativeArray<AgesWaterTile>(Mathf.NextPowerOfTwo((int)count), Allocator.Persistent);
                result = api.surface_select(ctx, m_Manager.World, &p, (AgesWaterTile*)frame.selection.GetUnsafePtr(), (uint)frame.selection.Length, &count);
            }
            if (result != AgesAbiH.AGES_OK || count == 0)
            {
                LastTileCount = 0;
                return false;
            }
            SortByDensity(frame, (int)count);
            LastTileCount = (int)count;
            return true;
        }

        void DropStaleCameras(EntityId keep)
        {
            List<EntityId> stale = null;
            foreach (var pair in m_Cameras)
                if (pair.Key != keep && Time.frameCount - pair.Value.lastFrame > 60) (stale ??= new List<EntityId>()).Add(pair.Key);
            if (stale == null) return;
            foreach (var key in stale)
            {
                var frame = m_Cameras[key];
                frame.tiles?.Release();
                if (frame.selection.IsCreated) frame.selection.Dispose();
                m_Cameras.Remove(key);
            }
        }

        // Counting sort by density, so each density is one instanced draw.
        void SortByDensity(CameraFrame frame, int count)
        {
            Array.Clear(frame.densityCount, 0, frame.densityCount.Length);
            for (int i = 0; i < count; ++i) frame.densityCount[Mathf.Min((int)frame.selection[i].density, 15)]++;
            int at = 0;
            for (int d = 0; d < 16; ++d)
            {
                frame.densityFirst[d] = at;
                at += frame.densityCount[d];
            }
            Ensure(ref frame.tiles, Mathf.NextPowerOfTwo(Mathf.Max(count, 16)), sizeof(AgesWaterTile));
            var sorted = new NativeArray<AgesWaterTile>(count, Allocator.Temp, NativeArrayOptions.UninitializedMemory);
            var cursor = stackalloc int[16];
            for (int d = 0; d < 16; ++d) cursor[d] = frame.densityFirst[d];
            for (int i = 0; i < count; ++i)
            {
                var tile = frame.selection[i];
                sorted[cursor[Mathf.Min((int)tile.density, 15)]++] = tile;
            }
            frame.tiles.SetData(sorted);
            sorted.Dispose();
        }
    }
}
