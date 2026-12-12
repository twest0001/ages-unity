// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>
    /// The native wind world of a scene: the global wind (along the transform's
    /// forward axis), every wind component, and the bone buffers the shaders read.
    /// Update schedules the simulation jobs, LateUpdate finishes and uploads them.
    /// </summary>
    [ExecuteAlways, DefaultExecutionOrder(-50), AddComponentMenu("AGES/Wind/Wind World")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindWorld.png")]
    public unsafe class WindWorld : MonoBehaviour, IHotSwapParticipant
    {
        const uint TracksPerJob = 4;

        public static WindWorld Main { get; private set; }

        [Header("Wind")]
        [Min(0)] public float speed = 5f;
        [Min(0)] public float amplitude = 1f;
        [Min(0)] public float turbulence = 1f;
        [Min(0), Tooltip("How fast the wind speed may change, in m/s per second. Foliage and characters read the same speed, so a low limit also flattens gusts. 0: no limit, the speed follows the Speed field exactly.")]
        public float speedChangeRate = 10f;

        [Header("Flutter")]
        [Min(0.01f)] public float minFlutterHz = 0.5f;
        [Min(0.01f)] public float maxFlutterHz = 12f;
        [Min(0)] public float rampStartSpeed = 3f;
        [Min(0)] public float rampEndSpeed = 20f;
        [Tooltip("Scale applied to the flutter frequency at the ramp start speed.")]
        public float frequencyScaleStart = 0.25f;
        [Tooltip("Scale applied to the flutter frequency at the ramp end speed.")]
        public float frequencyScaleEnd = 1f;
        [Tooltip("Scale applied to the flutter amplitude at the ramp start speed.")]
        public float amplitudeScaleStart = 1f;
        [Tooltip("Scale applied to the flutter amplitude at the ramp end speed.")]
        public float amplitudeScaleEnd = 1f;

        AgesWindWorld m_World;
        bool m_FrameOpen;
        JobHandle m_Job;
        AgesWindUpdateInfo m_Info;
        double m_LastTime;
        float m_SentChangeRate = -1f;

        readonly Dictionary<WindSource, ulong> m_Sources = new();
        readonly Dictionary<WindForce, ulong> m_Forces = new();
        readonly Dictionary<WindCapsule, ulong> m_Capsules = new();
        readonly Dictionary<WindVelocityVolume, ulong> m_Volumes = new();
        readonly Dictionary<WindSpecies, AgesWindSpecies> m_Species = new();
        readonly List<Component> m_Gone = new();

        NativeArray<AgesWindBoneXform> m_Bones, m_Previous, m_Last;
        NativeArray<AgesWindTrack> m_Tracks;
        readonly Dictionary<(ulong, ulong, uint), uint> m_LastOffsets = new();

        /// <summary>Changes whenever the native world is rebuilt: handles from before are void.</summary>
        public int Epoch { get; private set; }
        public GraphicsBuffer Bones { get; private set; }
        public GraphicsBuffer PreviousBones { get; private set; }
        public AgesWindUpdateInfo LastInfo => m_Info;
        public bool IsRunning => m_World.id != 0;
        public NativeArray<AgesWindTrack> Tracks => m_Tracks;

        public string SystemName => WindSystem.Name;

        void OnEnable()
        {
            if (Main == null) Main = this;
            HotSwap.Add(this);
        }

        void OnDisable()
        {
            Shutdown();
            HotSwap.Remove(this);
            if (Main == this) Main = null;
        }

        /// <summary>Destroys the native world; it is rebuilt on the next frame.</summary>
        public void Shutdown()
        {
            Flush();
            if (IsRunning && WindSystem.TryGetBackend(out var b)) b.api.world_destroy(b.ctx, m_World);
            m_World = default;
            m_Sources.Clear();
            m_Forces.Clear();
            m_Capsules.Clear();
            m_Volumes.Clear();
            m_Species.Clear();
            m_LastOffsets.Clear();
            if (m_Bones.IsCreated) m_Bones.Dispose();
            if (m_Previous.IsCreated) m_Previous.Dispose();
            if (m_Last.IsCreated) m_Last.Dispose();
            if (m_Tracks.IsCreated) m_Tracks.Dispose();
            Bones?.Release();
            PreviousBones?.Release();
            Bones = PreviousBones = null;
            m_Info = default;
        }

        bool EnsureWorld(out WindBackend b)
        {
            if (!WindSystem.TryGetBackend(out b)) return false;
            if (IsRunning) return true;
            var desc = new AgesWindWorldDesc
            {
                size = (uint)sizeof(AgesWindWorldDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
            };
            AgesWindWorld world;
            if (!WindSystem.Succeeded(b.api.world_create(b.ctx, &desc, &world), "world_create")) return false;
            m_World = world;
            m_SentChangeRate = -1f;
            Epoch++;
            return true;
        }

        /// <summary>Completes the open frame, if any. Needed before species and instances change.</summary>
        public void Flush()
        {
            if (!m_FrameOpen) return;
            m_Job.Complete();
            m_FrameOpen = false;
            if (WindSystem.TryGetBackend(out var b))
                WindSystem.Succeeded(b.api.update_end(b.ctx, m_World), "update_end");
        }

        void Update()
        {
            if (Main != this) return;
            Flush();
            if (!EnsureWorld(out var b)) return;
            SyncSources(b);
            SyncForces(b);
            SyncCapsules(b);
            SyncVolumes(b);
            SetWind(b);
            SetChangeRate(b);

            double now = Time.realtimeSinceStartupAsDouble;
            float dt = Application.isPlaying ? Time.deltaTime : Mathf.Clamp((float)(now - m_LastTime), 0f, 0.1f);
            m_LastTime = now;

            var info = new AgesWindUpdateInfo
            {
                size = (uint)sizeof(AgesWindUpdateInfo),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
            };
            if (!WindSystem.Succeeded(b.api.update_begin(b.ctx, m_World, dt, &info), "update_begin")) return;
            m_Info = info;
            m_FrameOpen = true;

            Reserve(ref m_Bones, (int)info.bone_count);
            var job = new SimulateJob
            {
                world = m_World,
                bones = (AgesWindBoneXform*)m_Bones.GetUnsafePtr(),
                boneCapacity = (uint)m_Bones.Length,
                first = 0,
                count = info.cardinal_count,
            };
            // Shared tracks first: fading instances read their state.
            var shared = job.Schedule(Batches(info.cardinal_count), 1);
            job.first = info.cardinal_count;
            job.count = info.track_count - info.cardinal_count;
            m_Job = job.Schedule(Batches(job.count), 1, shared);
            WindSystem.Handle.AddDependency(m_Job);
        }

        static int Batches(uint tracks) => (int)((tracks + TracksPerJob - 1) / TracksPerJob);

        static void Reserve<T>(ref NativeArray<T> array, int length) where T : unmanaged
        {
            if (array.IsCreated && array.Length >= length) return;
            if (array.IsCreated) array.Dispose();
            array = new NativeArray<T>(Mathf.NextPowerOfTwo(Mathf.Max(length, 256)), Allocator.Persistent);
        }

        void LateUpdate()
        {
            if (!m_FrameOpen) return;
            Flush();
            Publish();
        }

        // Builds the previous-pose array at this frame's offsets (tracks move in
        // the buffer when instances start or stop moving on their own) and uploads.
        void Publish()
        {
            if (!WindSystem.TryGetBackend(out var b)) return;
            int boneCount = (int)m_Info.bone_count;
            Reserve(ref m_Tracks, (int)m_Info.track_count);
            uint trackCount = 0;
            if (!WindSystem.Succeeded(b.api.tracks(b.ctx, m_World, (AgesWindTrack*)m_Tracks.GetUnsafePtr(),
                    (uint)m_Tracks.Length, &trackCount), "tracks")) return;
            if (boneCount == 0) return;
            Reserve(ref m_Previous, boneCount);

            for (int t = 0; t < trackCount; t++)
            {
                var track = m_Tracks[t];
                bool known = m_LastOffsets.TryGetValue(Key(track), out uint old) &&
                             (track.flags & AgesWindH.AGES_WIND_TRACK_NEW) == 0 && m_Last.IsCreated &&
                             old + track.bone_count <= m_Last.Length;
                var source = known ? m_Last : m_Bones;
                NativeArray<AgesWindBoneXform>.Copy(source, (int)(known ? old : track.bone_offset),
                    m_Previous, (int)track.bone_offset, (int)track.bone_count);
            }

            Ensure(boneCount);
            Bones.SetData(m_Bones, 0, 0, boneCount);
            PreviousBones.SetData(m_Previous, 0, 0, boneCount);

            Reserve(ref m_Last, boneCount);
            NativeArray<AgesWindBoneXform>.Copy(m_Bones, 0, m_Last, 0, boneCount);
            m_LastOffsets.Clear();
            for (int t = 0; t < trackCount; t++) m_LastOffsets[Key(m_Tracks[t])] = m_Tracks[t].bone_offset;
        }

        static (ulong, ulong, uint) Key(in AgesWindTrack t) =>
            (t.species.id, t.instance.id, t.instance.id == 0 ? t.octant : 0u);

        void Ensure(int count)
        {
            if (Bones != null && Bones.count >= count) return;
            Bones?.Release();
            PreviousBones?.Release();
            int capacity = Mathf.NextPowerOfTwo(count);
            Bones = new GraphicsBuffer(GraphicsBuffer.Target.Structured, capacity, sizeof(AgesWindBoneXform));
            PreviousBones = new GraphicsBuffer(GraphicsBuffer.Target.Structured, capacity, sizeof(AgesWindBoneXform));
        }

        // Largest finite rate the library accepts; it stands for "no limit".
        const float NoLimit = 1e9f;

        void SetChangeRate(in WindBackend b)
        {
            float rate = speedChangeRate > 0f ? speedChangeRate : NoLimit;
            if (rate == m_SentChangeRate) return;
            AgesWindTuning tuning;
            tuning.size = (uint)sizeof(AgesWindTuning);
            tuning.version = AgesWindH.AGES_WIND_STRUCT_VERSION;
            if (!WindSystem.Succeeded(b.api.get_tuning(b.ctx, m_World, &tuning), "get_tuning")) return;
            tuning.speed_rate_mps2 = rate;
            if (WindSystem.Succeeded(b.api.set_tuning(b.ctx, m_World, &tuning), "set_tuning")) m_SentChangeRate = rate;
        }

        void SetWind(in WindBackend b)
        {
            var wind = new AgesWindParams
            {
                size = (uint)sizeof(AgesWindParams),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                direction = WindMath.ToNative(transform.forward),
                speed_mps = speed,
                amplitude = amplitude,
                min_flutter_hz = minFlutterHz,
                max_flutter_hz = maxFlutterHz,
                flutter_ramp_start_mps = rampStartSpeed,
                flutter_ramp_end_mps = rampEndSpeed,
                flutter_frequency_scale_start = frequencyScaleStart,
                flutter_frequency_scale_end = frequencyScaleEnd,
                flutter_amplitude_scale_start = amplitudeScaleStart,
                flutter_amplitude_scale_end = amplitudeScaleEnd,
                turbulence_scale = turbulence,
            };
            WindSystem.Succeeded(b.api.set_wind(b.ctx, m_World, &wind), "set_wind");
        }

        // ---- components -> native objects ------------------------------------

        // The entries of `map` whose component is no longer active.
        List<Component> Stale<T>(Dictionary<T, ulong> map, List<T> active) where T : Component
        {
            m_Gone.Clear();
            foreach (var key in map.Keys)
                if (!active.Contains(key)) m_Gone.Add(key);
            return m_Gone;
        }

        void SyncSources(in WindBackend b)
        {
            foreach (Component gone in Stale(m_Sources, WindSource.Active))
            {
                var key = (WindSource)gone;
                b.api.source_destroy(b.ctx, m_World, new AgesWindSource { id = m_Sources[key] });
                m_Sources.Remove(key);
            }
            foreach (var source in WindSource.Active)
            {
                var desc = source.ToNative();
                if (m_Sources.TryGetValue(source, out ulong id))
                    b.api.source_update(b.ctx, m_World, new AgesWindSource { id = id }, &desc);
                else
                {
                    AgesWindSource created;
                    if (WindSystem.Succeeded(b.api.source_create(b.ctx, m_World, &desc, &created), "source_create"))
                        m_Sources[source] = created.id;
                }
            }
        }

        void SyncForces(in WindBackend b)
        {
            foreach (Component gone in Stale(m_Forces, WindForce.Active))
            {
                var key = (WindForce)gone;
                b.api.force_destroy(b.ctx, m_World, new AgesWindForce { id = m_Forces[key] });
                m_Forces.Remove(key);
            }
            foreach (var force in WindForce.Active)
            {
                var desc = force.ToNative();
                if (!m_Forces.TryGetValue(force, out ulong id))
                {
                    AgesWindForce created;
                    if (!WindSystem.Succeeded(b.api.force_create(b.ctx, m_World, &desc, &created), "force_create")) continue;
                    m_Forces[force] = id = created.id;
                }
                else b.api.force_update(b.ctx, m_World, new AgesWindForce { id = id }, &desc);
                for (; force.pendingEvents > 0; force.pendingEvents--)
                {
                    var e = force.EventToNative();
                    WindSystem.Succeeded(b.api.force_emit_event(b.ctx, m_World, new AgesWindForce { id = id }, &e), "force_emit_event");
                }
            }
        }

        void SyncCapsules(in WindBackend b)
        {
            foreach (Component gone in Stale(m_Capsules, WindCapsule.Active))
            {
                var key = (WindCapsule)gone;
                b.api.capsule_destroy(b.ctx, m_World, new AgesWindCapsule { id = m_Capsules[key] });
                m_Capsules.Remove(key);
            }
            foreach (var capsule in WindCapsule.Active)
            {
                var desc = capsule.ToNative();
                if (m_Capsules.TryGetValue(capsule, out ulong id))
                    b.api.capsule_update(b.ctx, m_World, new AgesWindCapsule { id = id }, &desc);
                else
                {
                    AgesWindCapsule created;
                    if (WindSystem.Succeeded(b.api.capsule_create(b.ctx, m_World, &desc, &created), "capsule_create"))
                        m_Capsules[capsule] = created.id;
                }
            }
        }

        void SyncVolumes(in WindBackend b)
        {
            foreach (Component gone in Stale(m_Volumes, WindVelocityVolume.Active))
            {
                var key = (WindVelocityVolume)gone;
                b.api.volume_destroy(b.ctx, m_World, new AgesWindVolume { id = m_Volumes[key] });
                m_Volumes.Remove(key);
            }
            foreach (var volume in WindVelocityVolume.Active)
            {
                var desc = volume.ToNative();
                if (!m_Volumes.TryGetValue(volume, out ulong id))
                {
                    AgesWindVolume created;
                    if (!WindSystem.Succeeded(b.api.volume_create(b.ctx, m_World, &desc, &created), "volume_create")) continue;
                    m_Volumes[volume] = id = created.id;
                    volume.dirty = true;
                }
                var velocities = volume.Velocities;
                if (!volume.dirty && volume.sentTransform == volume.transform.localToWorldMatrix) continue;
                if (WindSystem.Succeeded(b.api.volume_set(b.ctx, m_World, new AgesWindVolume { id = id }, &desc,
                        (AgesVec3*)velocities.GetUnsafeReadOnlyPtr(), (ulong)velocities.Length), "volume_set"))
                {
                    volume.dirty = false;
                    volume.sentTransform = volume.transform.localToWorldMatrix;
                }
            }
        }

        // ---- species and instances -------------------------------------------

        bool TryGetSpecies(in WindBackend b, WindSpecies species, out AgesWindSpecies handle)
        {
            if (m_Species.TryGetValue(species, out handle)) return true;
            if (!Register(b.api, b.ctx, species)) return false;
            var groups = stackalloc AgesWindGroup[(int)AgesWindH.AGES_WIND_MAX_GROUPS];
            int count = Mathf.Min(species.groups.Length, (int)AgesWindH.AGES_WIND_MAX_GROUPS);
            for (int i = 0; i < count; i++) groups[i] = species.groups[i].ToNative();
            var desc = new AgesWindSpeciesDesc
            {
                size = (uint)sizeof(AgesWindSpeciesDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                asset_id = species.assetId,
                max_active_tracks = (uint)species.maxActiveTracks,
                group_count = (uint)count,
                groups = groups,
            };
            AgesWindSpecies created;
            if (!WindSystem.Succeeded(b.api.species_create(b.ctx, m_World, &desc, &created), $"species_create({species.name})"))
                return false;
            m_Species[species] = handle = created;
            return true;
        }

        static bool Register(in AgesWindApi api, void* ctx, WindSpecies species)
        {
            fixed (byte* blob = species.skeletonBlob)
            {
                int r = api.asset_register(ctx, species.assetId, blob, (ulong)species.skeletonBlob.Length);
                // ERR_STATE: another world already uses this asset, which is fine.
                return r == AgesAbiH.AGES_ERR_STATE || WindSystem.Succeeded(r, $"asset_register({species.name})");
            }
        }

        public bool CreateInstances(WindSpecies species, NativeArray<AgesTransform> transforms,
                                    NativeArray<AgesWindInstance> handles)
        {
            Flush();
            if (!species || !species.IsCooked || !EnsureWorld(out var b)) return false;
            if (!TryGetSpecies(b, species, out var handle)) return false;
            return WindSystem.Succeeded(b.api.instances_create(b.ctx, m_World, handle,
                (AgesTransform*)transforms.GetUnsafeReadOnlyPtr(), (uint)transforms.Length,
                (AgesWindInstance*)handles.GetUnsafePtr()), "instances_create");
        }

        public void DestroyInstances(NativeArray<AgesWindInstance> handles)
        {
            Flush();
            if (!IsRunning || !handles.IsCreated || !WindSystem.TryGetBackend(out var b)) return;
            b.api.instances_destroy(b.ctx, m_World, (AgesWindInstance*)handles.GetUnsafeReadOnlyPtr(), (uint)handles.Length);
        }

        public bool GetBoneOffsets(NativeArray<AgesWindInstance> handles, NativeArray<uint> offsets)
        {
            if (!IsRunning || !WindSystem.TryGetBackend(out var b)) return false;
            return WindSystem.Succeeded(b.api.instance_bone_offsets(b.ctx, m_World,
                (AgesWindInstance*)handles.GetUnsafeReadOnlyPtr(), (uint*)offsets.GetUnsafePtr(), (uint)handles.Length),
                "instance_bone_offsets");
        }

        /// <summary>The wind at a world position.</summary>
        public bool Sample(Vector3 position, out Vector3 velocity)
        {
            velocity = default;
            if (!IsRunning || !WindSystem.TryGetBackend(out var b)) return false;
            var p = WindMath.ToNative(position);
            AgesWindSample sample;
            if (b.api.sample(b.ctx, m_World, &p, &sample, 1) < 0) return false;
            velocity = WindMath.ToUnity(sample.velocity_mps);
            return true;
        }

        // ---- hot swap ---------------------------------------------------------

        public bool ReRegisterAssets(void* ctx, void* api)
        {
            var table = *(AgesWindApi*)api;
            bool ok = true;
            foreach (var species in m_Species.Keys)
                if (species) ok &= Register(table, ctx, species);
            return ok;
        }

        public void OnSwapped(in AgesSwapReport report)
        {
            // Velocity grids are not part of the state: send them again.
            foreach (var volume in WindVelocityVolume.Active) volume.dirty = true;
            m_SentChangeRate = -1f; // the loaded state carries its own tuning
        }

        [BurstCompile]
        struct SimulateJob : IJobParallelFor
        {
            public AgesWindWorld world;
            [NativeDisableUnsafePtrRestriction] public AgesWindBoneXform* bones;
            public uint boneCapacity;
            public uint first, count;

            public void Execute(int index)
            {
                uint start = (uint)index * TracksPerJob;
                uint n = count - start < TracksPerJob ? count - start : TracksPerJob;
                var view = new AgesView { data = bones, count = boneCapacity, stride = (uint)sizeof(AgesWindBoneXform) };
                ref var slot = ref WindShared.Slot.Data;
                slot.api.simulate(slot.ctx, world, first + start, n, &view);
            }
        }
    }
}
