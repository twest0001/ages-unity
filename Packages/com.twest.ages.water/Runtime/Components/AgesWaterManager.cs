// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>
    /// Owns the water world: sends bodies, exclusions and floaters to the library,
    /// steps them in FixedUpdate and applies the forces. One per scene.
    /// </summary>
    [AddComponentMenu("AGES/Water/Water Manager")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(-50)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // kept by OnEnable/OnDisable
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed unsafe class AgesWaterManager : MonoBehaviour
    {
        public static AgesWaterManager Instance { get; private set; }

        [Min(1f)] public float waterDensity = 1000f;
        [Min(0f), Tooltip("Drag of box and hull shapes.")] public float shapeDrag = 1f;
        [Min(0f), Tooltip("Lift of box and hull shapes.")] public float shapeLift;
        [Min(1), Tooltip("Floaters per job.")] public int floatersPerJob = 8;

        sealed class WaveSet
        {
            public AgesWaterWaves handle;
            public int version, stamp;
        }

        struct TerrainEntry
        {
            public ulong id;
            public int version;
            public uint generation;
        }

        static ulong s_NextTerrain = 1;

        AgesWaterWorld m_World;
        uint m_Generation;
        readonly Dictionary<AgesWaterWavesAsset, WaveSet> m_Waves = new Dictionary<AgesWaterWavesAsset, WaveSet>();
        readonly Dictionary<AgesWaterHeightmap, TerrainEntry> m_Terrains = new Dictionary<AgesWaterHeightmap, TerrainEntry>();
        readonly List<KeyValuePair<AgesWaterVolume, AgesWaterBody>> m_Bodies = new List<KeyValuePair<AgesWaterVolume, AgesWaterBody>>();
        readonly List<KeyValuePair<AgesBuoyancy, AgesWaterFloater>> m_Floaters = new List<KeyValuePair<AgesBuoyancy, AgesWaterFloater>>();
        readonly List<AgesBuoyancy> m_Stepped = new List<AgesBuoyancy>();
        readonly List<AgesWaterWaves> m_StaleWaves = new List<AgesWaterWaves>();
        readonly List<BoxCollider> m_Boxes = new List<BoxCollider>();
        readonly Dictionary<int, AgesWaterVolume> m_ByIndex = new Dictionary<int, AgesWaterVolume>();
        int m_ByIndexCounter = -1;
        NativeArray<AgesWaterFloaterState> m_States;
        NativeArray<AgesWaterFloaterResult> m_Results;
        NativeArray<AgesWaterExclusion> m_Exclusions;
        int m_ExclusionCount;

        // ---- read by the surface renderer -----------------------------------

        public AgesWaterWorld World => m_World;
        public SystemHandle<AgesWaterApi> Handle => WaterSystem.Handle;
        public bool IsReady => m_World.id != 0;
        public double WaveTime => Time.timeAsDouble;
        /// <summary>Moves whenever bodies or waves change.</summary>
        public int ChangeCounter { get; private set; }

        /// <summary>The volume behind a gpu_data body index.</summary>
        public AgesWaterVolume VolumeAt(int bodyIndex)
        {
            if (m_ByIndexCounter != ChangeCounter && IsReady)
            {
                m_ByIndex.Clear();
                ref var api = ref Handle.Api;
                foreach (var pair in m_Bodies)
                {
                    var info = new AgesWaterBodyInfo { size = (uint)sizeof(AgesWaterBodyInfo), version = AgesWaterH.AGES_WATER_BODY_INFO_VERSION };
                    if (api.body_info(Handle.Context, m_World, pair.Value, &info) == AgesAbiH.AGES_OK)
                        m_ByIndex[(int)info.body_index] = pair.Key;
                }
                m_ByIndexCounter = ChangeCounter;
            }
            return m_ByIndex.TryGetValue(bodyIndex, out var v) ? v : null;
        }

        /// <summary>The water at one point. False when there is no world or no body there.</summary>
        public bool TrySample(Vector3 position, bool waves, out AgesWaterSample sample)
        {
            sample = default;
            if (!IsReady) return false;
            var p = WaterSystem.V(position);
            AgesWaterSample s;
            uint flags = waves ? AgesWaterH.AGES_WATER_QUERY_WAVES : 0u;
            if (Handle.Api.query(Handle.Context, m_World, WaveTime, &p, 1, flags, &s) != AgesAbiH.AGES_OK) return false;
            sample = s;
            return (s.flags & AgesWaterH.AGES_WATER_SAMPLE_HAS_BODY) != 0;
        }

        [BurstCompile]
        struct QueryJob : IJobParallelForBatch
        {
            public AgesWaterWorld world;
            public double time;
            public uint flags;
            [ReadOnly] public NativeArray<Vector3> positions;
            [NativeDisableParallelForRestriction] public NativeArray<AgesWaterSample> samples;

            public void Execute(int start, int count)
            {
                ref var slot = ref WaterShared.Slot.Data;
                var p = (AgesVec3*)positions.GetUnsafeReadOnlyPtr() + start;
                var s = (AgesWaterSample*)samples.GetUnsafePtr() + start;
                slot.api.query(slot.ctx, world, time, p, (uint)count, flags, s);
            }
        }

        /// <summary>Samples many points on worker threads; complete the handle before reading.</summary>
        public JobHandle QueryAsync(NativeArray<Vector3> positions, NativeArray<AgesWaterSample> samples,
                                    uint flags = AgesWaterH.AGES_WATER_QUERY_WAVES, JobHandle dependsOn = default)
        {
            if (!IsReady || positions.Length == 0 || samples.Length < positions.Length) return dependsOn;
            var job = new QueryJob { world = m_World, time = WaveTime, flags = flags, positions = positions, samples = samples }
                .ScheduleBatch(positions.Length, 64, dependsOn);
            Handle.AddDependency(job);
            return job;
        }

        // ---- lifetime ---------------------------------------------------------

        void OnEnable()
        {
            if (Instance != null && Instance != this)
            {
                Debug.LogWarning("[ages:water] a second Water Manager is ignored", this);
                enabled = false;
                return;
            }
            Instance = this;
            m_Exclusions = new NativeArray<AgesWaterExclusion>((int)AgesWaterH.AGES_WATER_MAX_EXCLUSIONS, Allocator.Persistent);
            if (!WaterSystem.TryOpen()) return;
            Handle.Closed += Forget;
            CreateWorld();
        }

        void OnDisable()
        {
            if (Instance != this) return;
            Instance = null;
            Handle.Closed -= Forget;
            if (IsReady && Handle.IsAttached)
            {
                Handle.Complete();
                var ctx = Handle.Context;
                ref var api = ref Handle.Api;
                api.world_destroy(ctx, m_World); // takes its bodies and floaters with it
                foreach (var set in m_Waves.Values) if (set.handle.id != 0) api.waves_destroy(ctx, set.handle);
                foreach (var terrain in m_Terrains.Values) api.terrain_unregister(ctx, terrain.id);
            }
            Forget();
            if (m_Exclusions.IsCreated) m_Exclusions.Dispose();
            if (m_States.IsCreated) m_States.Dispose();
            if (m_Results.IsCreated) m_Results.Dispose();
        }

        void Forget()
        {
            m_World = default;
            foreach (var pair in m_Bodies) if (pair.Key != null) pair.Key.Body = default;
            foreach (var pair in m_Floaters) if (pair.Key != null) pair.Key.Floater = default;
            m_Bodies.Clear();
            m_Floaters.Clear();
            m_Waves.Clear();
            m_Terrains.Clear();
            m_ExclusionCount = 0;
            // Everything still in the scene is sent again to the next world.
            foreach (var volume in AgesWaterVolume.Active) volume.Dirty = true;
            foreach (var floater in AgesBuoyancy.Active) floater.Dirty = true;
            ChangeCounter++;
        }

        AgesWaterWorldDesc WorldDesc() => new AgesWaterWorldDesc
        {
            size = (uint)sizeof(AgesWaterWorldDesc), version = AgesWaterH.AGES_WATER_WORLD_DESC_VERSION,
            gravity = Mathf.Max(Physics.gravity.magnitude, 0.01f), water_density_kg_m3 = waterDensity,
            water_drag = shapeDrag, water_lift = shapeLift, max_subdivisions = 2, min_subdivision_volume_m3 = 1.953125f,
        };

        void CreateWorld()
        {
            var desc = WorldDesc();
            AgesWaterWorld world;
            if (Ok(Handle.Api.world_create(Handle.Context, &desc, &world), "world_create", this)) m_World = world;
            m_Generation = Handle.Generation;
            ChangeCounter++;
        }

        static bool Ok(int result, string what, Object context)
        {
            if (result == AgesAbiH.AGES_OK) return true;
            Debug.LogWarning($"[ages:water] {what} failed ({result}) for '{(context != null ? context.name : "?")}'", context);
            return false;
        }

        // ---- step ----------------------------------------------------------------

        void FixedUpdate()
        {
            if (!Handle.IsAttached) return;
            Handle.Complete(); // MAIN calls follow
            if (m_Generation != Handle.Generation) AfterSwap();
            if (!IsReady) return;
            SyncBodies();
            SyncExclusions();
            Step(Time.fixedDeltaTime);
        }

        /// <summary>The swapped library restored its state; assets are the host's to register again.</summary>
        void AfterSwap()
        {
            m_Generation = Handle.Generation;
            var desc = WorldDesc();
            if (Handle.Api.world_set(Handle.Context, m_World, &desc) != AgesAbiH.AGES_OK)
            {
                Forget(); // the state did not survive: build it all again
                CreateWorld();
            }
            ChangeCounter++; // terrains re-register through their stored generation
        }

        // ---- bodies ----------------------------------------------------------------

        void SyncBodies()
        {
            var ctx = Handle.Context;
            ref var api = ref Handle.Api;

            for (int i = m_Bodies.Count - 1; i >= 0; --i)
            {
                var volume = m_Bodies[i].Key;
                if (volume != null && volume.isActiveAndEnabled) continue;
                api.body_destroy(ctx, m_World, m_Bodies[i].Value);
                if (volume != null) volume.Body = default;
                m_Bodies.RemoveAt(i);
                ChangeCounter++;
            }

            foreach (var volume in AgesWaterVolume.Active)
            {
                var waves = Waves(volume.Waves);
                int terrainVersion = volume.heightmap != null ? volume.heightmap.Version + 1 : 0;
                ulong terrain = TerrainId(volume.heightmap);
                var matrix = volume.transform.localToWorldMatrix;
                int waveStamp = volume.Waves != null && m_Waves.TryGetValue(volume.Waves, out var set) ? set.stamp : 0;
                bool changed = volume.Dirty || volume.SentTransform != matrix || volume.SentWaves != waveStamp ||
                               volume.SentHeightmap != terrainVersion;
                if (!changed) continue;
                volume.Dirty = false;
                volume.SentTransform = matrix;
                volume.SentWaves = waveStamp;
                volume.SentHeightmap = terrainVersion;
                if (volume.points.Count < volume.MinPoints) continue;
                Send(volume, waves, terrain);
                ChangeCounter++;
            }

            // Wave sets replaced above are free now.
            foreach (var stale in m_StaleWaves) api.waves_destroy(ctx, stale);
            m_StaleWaves.Clear();
        }

        AgesWaterWaves Waves(AgesWaterWavesAsset asset)
        {
            if (asset == null) return default;
            if (m_Waves.TryGetValue(asset, out var set) && set.version == asset.Version) return set.handle;
            AgesWaterWaves handle;
            bool created = Ok(asset.Create(ref Handle.Api, Handle.Context, &handle), "waves_create", asset);
            if (set == null) m_Waves[asset] = set = new WaveSet();
            if (!created)
            {
                set.version = asset.Version; // keep the old waves; try again after the next edit
                return set.handle;
            }
            if (set.handle.id != 0) m_StaleWaves.Add(set.handle);
            set.handle = handle;
            set.version = asset.Version;
            set.stamp = ++ChangeCounter;
            return handle;
        }

        ulong TerrainId(AgesWaterHeightmap map)
        {
            if (map == null || !map.IsValid) return 0;
            bool known = m_Terrains.TryGetValue(map, out var t);
            if (known && t.version == map.Version && t.generation == Handle.Generation) return t.id;
            if (!known) t.id = s_NextTerrain++;
            fixed (float* heights = map.heights)
            {
                var desc = new AgesWaterTerrainDesc
                {
                    size = (uint)sizeof(AgesWaterTerrainDesc), version = AgesWaterH.AGES_WATER_TERRAIN_DESC_VERSION,
                    columns = (uint)map.columns, rows = (uint)map.rows,
                    origin = WaterSystem.V(map.origin), spacing = map.spacing, heights = heights,
                };
                if (!Ok(Handle.Api.terrain_register(Handle.Context, t.id, &desc), "terrain_register", map)) return 0;
            }
            t.version = map.Version;
            t.generation = Handle.Generation;
            m_Terrains[map] = t;
            return t.id;
        }

        void Send(AgesWaterVolume volume, AgesWaterWaves waves, ulong terrain)
        {
            var t = volume.transform;
            int count = Mathf.Min(volume.points.Count, (int)AgesWaterH.AGES_WATER_MAX_SPLINE_POINTS);
            var points = new NativeArray<AgesWaterSplinePoint>(count, Allocator.Temp);
            for (int i = 0; i < count; ++i)
            {
                var p = volume.points[i];
                points[i] = new AgesWaterSplinePoint
                {
                    position = WaterSystem.V(t.TransformPoint(p.position)), width = p.width,
                    arrive_tangent = WaterSystem.V(t.TransformVector(p.arriveTangent)), depth = p.depth,
                    leave_tangent = WaterSystem.V(t.TransformVector(p.leaveTangent)), velocity = p.velocity,
                };
            }

            int islandCount = 0, islandPoints = 0;
            int maxIslands = Mathf.Min(volume.islands.Count, (int)AgesWaterH.AGES_WATER_MAX_ISLANDS);
            for (int i = 0; i < maxIslands; ++i)
                if (volume.islands[i].points != null && volume.islands[i].points.Length >= 3)
                    islandPoints += Mathf.Min(volume.islands[i].points.Length, (int)AgesWaterH.AGES_WATER_MAX_ISLAND_POINTS);
            var flat = new NativeArray<AgesVec3>(Mathf.Max(islandPoints, 1), Allocator.Temp);
            var islands = new NativeArray<AgesWaterIsland>(Mathf.Max(maxIslands, 1), Allocator.Temp);
            var flatPtr = (AgesVec3*)flat.GetUnsafePtr();
            int offset = 0;
            for (int i = 0; i < maxIslands; ++i)
            {
                var source = volume.islands[i].points;
                if (source == null || source.Length < 3) continue;
                int n = Mathf.Min(source.Length, (int)AgesWaterH.AGES_WATER_MAX_ISLAND_POINTS);
                for (int j = 0; j < n; ++j) flatPtr[offset + j] = WaterSystem.V(t.TransformPoint(source[j]));
                islands[islandCount++] = new AgesWaterIsland { points = flatPtr + offset, count = (uint)n };
                offset += n;
            }

            uint flags = 0;
            if (volume.autoTangents) flags |= AgesWaterH.AGES_WATER_BODY_AUTO_TANGENTS;
            var desc = new AgesWaterBodyDesc
            {
                size = (uint)sizeof(AgesWaterBodyDesc), version = AgesWaterH.AGES_WATER_BODY_DESC_VERSION,
                type = volume.BodyType, priority = volume.priority, flags = flags,
                point_count = (uint)count, points = (AgesWaterSplinePoint*)points.GetUnsafePtr(),
                waves = waves, terrain_id = terrain, height_offset = volume.heightOffset, fixed_depth = volume.fixedDepth,
                target_wave_mask_depth = volume.waveFadeDepth, ocean_fallback_depth = volume.oceanFallbackDepth,
                island_count = (uint)islandCount, islands = (AgesWaterIsland*)islands.GetUnsafePtr(),
                user_id = unchecked((ulong)volume.GetHashCode()),
            };

            if (volume.Body.id == 0)
            {
                AgesWaterBody body;
                if (!Ok(Handle.Api.body_create(Handle.Context, m_World, &desc, &body), "body_create", volume)) return;
                volume.Body = body;
                m_Bodies.Add(new KeyValuePair<AgesWaterVolume, AgesWaterBody>(volume, body));
            }
            else Ok(Handle.Api.body_set(Handle.Context, m_World, volume.Body, &desc), "body_set", volume);
        }

        void SyncExclusions()
        {
            var next = stackalloc AgesWaterExclusion[(int)AgesWaterH.AGES_WATER_MAX_EXCLUSIONS];
            int count = 0;
            foreach (var box in AgesWaterExclusionBox.Active)
            {
                if (count >= (int)AgesWaterH.AGES_WATER_MAX_EXCLUSIONS) break;
                if (box.only != null && box.only.Body.id == 0) continue;
                var t = box.transform;
                var scale = t.lossyScale;
                var half = Vector3.Scale(box.size, scale) * 0.5f;
                next[count++] = new AgesWaterExclusion
                {
                    center = WaterSystem.V(t.TransformPoint(box.center)), rotation = WaterSystem.Q(t.rotation),
                    half_extents = WaterSystem.V(new Vector3(Mathf.Abs(half.x), Mathf.Abs(half.y), Mathf.Abs(half.z))),
                    body = box.only != null ? box.only.Body : default,
                };
            }
            var sent = (AgesWaterExclusion*)m_Exclusions.GetUnsafePtr();
            long bytes = count * (long)sizeof(AgesWaterExclusion);
            if (count == m_ExclusionCount && (count == 0 || UnsafeUtility.MemCmp(next, sent, bytes) == 0)) return;
            if (!Ok(Handle.Api.exclusion_set(Handle.Context, m_World, next, (uint)count), "exclusion_set", this)) return;
            UnsafeUtility.MemCpy(sent, next, bytes);
            m_ExclusionCount = count;
        }

        // ---- floaters -----------------------------------------------------------

        bool SyncFloater(AgesBuoyancy b)
        {
            int presetVersion = b.preset != null ? b.preset.Version : 0;
            // Unchanged since the last send, which may have been refused.
            if (!b.Dirty && b.PresetVersion == presetVersion) return b.Floater.id != 0;
            b.Adapter ??= WaterBodyAdapters.For(b.gameObject);
            if (b.Adapter == null) return false;

            var pontoons = stackalloc AgesWaterPontoon[(int)AgesWaterH.AGES_WATER_MAX_PONTOONS];
            var shapes = stackalloc AgesWaterShape[(int)AgesWaterH.AGES_WATER_MAX_SHAPES];
            int pontoonCount = 0, shapeCount = 0;
            if (b.mode == BuoyancyMode.Pontoons)
            {
                for (int i = 0; b.pontoons != null && i < b.pontoons.Length && pontoonCount < (int)AgesWaterH.AGES_WATER_MAX_PONTOONS; ++i)
                    pontoons[pontoonCount++] = new AgesWaterPontoon
                    {
                        position = WaterSystem.V(b.pontoons[i].position), radius = Mathf.Max(b.pontoons[i].radius, 0.001f),
                    };
            }
            else
            {
                b.GetComponentsInChildren(false, m_Boxes);
                var inverse = Quaternion.Inverse(b.transform.rotation);
                foreach (var box in m_Boxes)
                {
                    if (shapeCount >= (int)AgesWaterH.AGES_WATER_MAX_SHAPES) break;
                    if (box.isTrigger) continue;
                    var t = box.transform;
                    var scale = t.lossyScale;
                    shapes[shapeCount++] = new AgesWaterShape
                    {
                        kind = AgesWaterH.AGES_WATER_SHAPE_BOX,
                        local = new AgesTransform
                        {
                            rot = WaterSystem.Q(inverse * t.rotation),
                            pos = WaterSystem.V(inverse * (t.TransformPoint(box.center) - b.transform.position)),
                            scale = WaterSystem.V(new Vector3(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z))),
                        },
                        half_extents = WaterSystem.V(box.size * 0.5f),
                    };
                }
            }
            if (pontoonCount == 0 && shapeCount == 0) return false;

            var desc = new AgesWaterFloaterDesc
            {
                size = (uint)sizeof(AgesWaterFloaterDesc), version = AgesWaterH.AGES_WATER_FLOATER_DESC_VERSION,
                mode = (int)b.mode, pontoon_count = (uint)pontoonCount, shape_count = (uint)shapeCount,
                pontoons = pontoons, shapes = shapes, buoyancy = b.Settings.ToNative(pontoonCount),
                user_id = unchecked((ulong)b.GetHashCode()),
            };
            b.Dirty = false;
            b.PresetVersion = presetVersion;
            if (b.Floater.id != 0)
                return Ok(Handle.Api.floater_set(Handle.Context, m_World, b.Floater, &desc), "floater_set", b);
            AgesWaterFloater floater;
            if (!Ok(Handle.Api.floater_create(Handle.Context, m_World, &desc, &floater), "floater_create", b)) return false;
            b.Floater = floater;
            m_Floaters.Add(new KeyValuePair<AgesBuoyancy, AgesWaterFloater>(b, floater));
            return true;
        }

        [BurstCompile]
        struct StepJob : IJobParallelForBatch
        {
            public AgesWaterWorld world;
            [NativeDisableUnsafePtrRestriction] public AgesWaterFloaterResult* results;

            public void Execute(int start, int count)
            {
                ref var slot = ref WaterShared.Slot.Data;
                slot.api.step_range(slot.ctx, world, (uint)start, (uint)count, results);
            }
        }

        void Step(float dt)
        {
            var ctx = Handle.Context;
            ref var api = ref Handle.Api;
            for (int i = m_Floaters.Count - 1; i >= 0; --i)
            {
                var b = m_Floaters[i].Key;
                if (b != null && b.isActiveAndEnabled) continue;
                api.floater_destroy(ctx, m_World, m_Floaters[i].Value);
                if (b != null) b.Floater = default;
                m_Floaters.RemoveAt(i);
            }

            int capacity = Mathf.NextPowerOfTwo(Mathf.Max(AgesBuoyancy.Active.Count, 16));
            if (!m_States.IsCreated || m_States.Length < capacity)
            {
                if (m_States.IsCreated) m_States.Dispose();
                if (m_Results.IsCreated) m_Results.Dispose();
                m_States = new NativeArray<AgesWaterFloaterState>(capacity, Allocator.Persistent);
                m_Results = new NativeArray<AgesWaterFloaterResult>(capacity, Allocator.Persistent);
            }

            m_Stepped.Clear();
            foreach (var b in AgesBuoyancy.Active)
            {
                if (!SyncFloater(b)) continue;
                var state = new AgesWaterFloaterState { floater = b.Floater };
                if (!b.Adapter.TryRead(ref state, out var position, out var rotation) || !(state.mass_kg > 0f)) continue;
                state.position = WaterSystem.V(position);
                state.rotation = WaterSystem.Q(rotation);
                m_States[m_Stepped.Count] = state;
                m_Stepped.Add(b);
            }

            // Runs even with no floaters, so that the debug snapshot empties.
            int count = m_Stepped.Count;
            var states = (AgesWaterFloaterState*)m_States.GetUnsafePtr();
            if (!Ok(api.step_begin(ctx, m_World, WaveTime, dt, states, (uint)count), "step_begin", this)) return;
            if (count > 0)
                new StepJob { world = m_World, results = (AgesWaterFloaterResult*)m_Results.GetUnsafePtr() }
                    .ScheduleBatch(count, Mathf.Max(floatersPerJob, 1)).Complete();
            Ok(api.step_end(ctx, m_World), "step_end", this);

            for (int i = 0; i < count; ++i)
            {
                var result = m_Results[i];
                var b = m_Stepped[i];
                // Out of the water there is nothing to apply, and a sleeping body stays asleep.
                if ((result.flags & AgesWaterH.AGES_WATER_RESULT_IN_WATER) != 0) b.Adapter.Apply(result);
                b.Report(result); // user callbacks last
            }
        }
    }
}
