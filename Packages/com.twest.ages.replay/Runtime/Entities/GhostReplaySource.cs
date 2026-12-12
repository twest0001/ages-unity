// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Entities;
using Unity.Netcode;
using Unity.Transforms;
using UnityEngine;

namespace Ages.Replay.Entities
{
    public enum GhostReplayWorld
    {
        /// <summary>What happened: the server world, once per simulation tick.</summary>
        Server,
        /// <summary>What this client saw: interpolated ghosts, once per presented frame.</summary>
        Client,
    }

    /// <summary>
    /// Records the ghosts of one netcode world. Put it next to a Replay Recorder;
    /// GhostReplayRecordSystem calls it from inside that world.
    /// </summary>
    [AddComponentMenu("AGES/Replay/Ghost Replay Source")]
    [RequireComponent(typeof(ReplayRecorder))]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayRecordable.png")]
    [HelpURL(ReplayDocs.Url)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // sources register while recording
    public sealed class GhostReplaySource : MonoBehaviour, IReplayClockSource
    {
        [Tooltip("Record the server world, which is what happened, or the client world, which is what this client saw.")]
        public GhostReplayWorld world = GhostReplayWorld.Server;
        [Tooltip("Config that lists the ghost types and components to record.")]
        public GhostReplayConfig config;

        static List<GhostReplaySource> s_Clocked;

        sealed class Class
        {
            public uint index;
            public ComponentType[] components;
            public int[] sizes;
        }

        readonly Dictionary<ulong, Class> _classes = new Dictionary<ulong, Class>();
        readonly Dictionary<ulong, ulong> _live = new Dictionary<ulong, ulong>(); // key -> last capture seen
        readonly List<ulong> _gone = new List<ulong>();
        ReplayClassRegistry _registry;
        Action<double, uint> _tick;
        ulong _capture;
        World _world;
        EntityQuery _query;
        double _origin = double.NaN;
        uint _lastTick;

        public int RecordedGhosts => _live.Count;

        /// <summary>Called after each capture, with the world's ghosts as just recorded.</summary>
        public event Action<ReplayFrameWriter> Captured;

        public static ulong Key(in GhostInstance ghost) =>
            (uint)ghost.ghostId | ((ulong)ghost.spawnTick.SerializedData << 32);

        bool IReplayClockSource.DrivesTicks => true;

        void OnEnable() { } // gives the component its enable toggle
        void OnDisable() => ((IReplayClockSource)this).StopClock();

        void IReplayClockSource.StartClock(Action<double, uint> tick)
        {
            _tick = tick;
            _origin = double.NaN;
            _lastTick = 0;
            s_Clocked ??= new List<GhostReplaySource>();
            if (!s_Clocked.Contains(this)) s_Clocked.Add(this);
        }

        void IReplayClockSource.StopClock()
        {
            _tick = null;
            s_Clocked?.Remove(this);
        }

        /// <summary>Called by the record systems from inside their world.</summary>
        internal static void Pump(World world, GhostReplayWorld kind, uint tick, double time)
        {
            if (s_Clocked == null) return;
            for (int i = 0; i < s_Clocked.Count; i++)
            {
                var s = s_Clocked[i];
                if (s == null || s.world != kind || s._tick == null) continue;
                if (kind == GhostReplayWorld.Server && tick == s._lastTick) continue;
                if (s._world != null && s._world != world && s._world.IsCreated) continue;
                s.Bind(world);
                s._lastTick = tick;
                if (double.IsNaN(s._origin)) s._origin = time;
                s._tick(time - s._origin, tick);
            }
        }

        void Bind(World world)
        {
            if (_world == world) return;
            _world = world;
            _query = world.EntityManager.CreateEntityQuery(ComponentType.ReadOnly<GhostInstance>(), ComponentType.ReadOnly<GhostType>());
        }

        void IReplaySource.BeginRecording(ReplayClassRegistry classes)
        {
            _registry = classes;
            _classes.Clear();
            _live.Clear();
            _world = null;
        }

        void IReplaySource.EndRecording()
        {
            _registry = null;
            _classes.Clear();
            _live.Clear();
        }

        Class GetClass(ulong classKey)
        {
            if (_classes.TryGetValue(classKey, out var c)) return c;
            var entry = config != null ? config.Find(classKey) : null;
            var layout = new ReplayChannelLayout();
            layout.Add(ReplayChannel.Transform("transform"));
            var types = new List<ComponentType>();
            var sizes = new List<int>();
            if (entry != null)
                foreach (var typeName in entry.components)
                {
                    var type = Type.GetType(typeName);
                    var reason = GhostReplayConfig.Reject(type);
                    if (reason == null && layout.Count >= AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS) reason = "too many channels";
                    if (reason != null)
                    {
                        Debug.LogWarning($"[ages:replay] {entry.name}: '{typeName}' is not recorded: {reason}", this);
                        continue;
                    }
                    int size = TypeManager.GetTypeInfo(TypeManager.GetTypeIndex(type)).TypeSize;
                    layout.Add(ReplayChannel.Bytes(GhostReplayConfig.ChannelName(type), size));
                    types.Add(ComponentType.ReadOnly(type));
                    sizes.Add(size);
                }
            string className = entry != null && !string.IsNullOrEmpty(entry.name) ? entry.name : $"ghost:{classKey:x16}";
            c = new Class { index = _registry.Register(classKey, className, layout), components = types.ToArray(), sizes = sizes.ToArray() };
            _classes.Add(classKey, c);
            return c;
        }

        void IReplaySource.Capture(ReplayFrameWriter frame)
        {
            if (_world == null || !_world.IsCreated) return;
            var em = _world.EntityManager;
            _query.CompleteDependency();
            _capture++;

            var instanceType = em.GetComponentTypeHandle<GhostInstance>(true);
            var ghostType = em.GetComponentTypeHandle<GhostType>(true);
            var ownerType = em.GetComponentTypeHandle<GhostOwner>(true);
            var transformType = em.GetComponentTypeHandle<LocalTransform>(true);
            em.CompleteDependencyBeforeRO<GhostOwner>();
            em.CompleteDependencyBeforeRO<LocalTransform>();

            using var chunks = _query.ToArchetypeChunkArray(Allocator.Temp);
            foreach (var chunk in chunks)
            {
                var instances = chunk.GetNativeArray(ref instanceType);
                var types = chunk.GetNativeArray(ref ghostType);
                bool hasOwner = chunk.Has(ref ownerType), hasTransform = chunk.Has(ref transformType);
                var owners = hasOwner ? chunk.GetNativeArray(ref ownerType) : default;
                var transforms = hasTransform ? chunk.GetNativeArray(ref transformType) : default;

                // Ghosts of one chunk share a ghost type (GhostTypePartition).
                var current = default(GhostType);
                Class cls = null;
                for (int i = 0; i < chunk.Count; i++)
                {
                    var ghost = instances[i];
                    if (ghost.ghostId == 0) continue; // not yet assigned by the send system
                    if (cls == null || types[i] != current)
                    {
                        current = types[i];
                        cls = GetClass(GhostReplayConfig.Fold((Unity.Entities.Hash128)current));
                    }
                    ulong key = Key(ghost);
                    if (!frame.TryGetSlot(key, out uint slot))
                        slot = frame.Spawn(key, cls.index, hasOwner ? (uint)Math.Max(0, owners[i].NetworkId) : 0u);
                    _live[key] = _capture;
                    if (hasTransform)
                    {
                        var t = transforms[i];
                        var value = ReplayFrameWriter.ToAges(t.Position, t.Rotation, new Vector3(t.Scale, t.Scale, t.Scale));
                        frame.WriteTransform(cls.index, 0, slot, value);
                    }
                }

                for (int c = 0; cls != null && c < cls.components.Length; c++)
                {
                    var handle = em.GetDynamicComponentTypeHandle(cls.components[c]);
                    if (!chunk.Has(ref handle)) continue;
                    int size = cls.sizes[c];
                    var bytes = chunk.GetDynamicComponentDataArrayReinterpret<byte>(ref handle, size);
                    for (int i = 0; i < chunk.Count; i++)
                    {
                        if (instances[i].ghostId == 0 || !frame.TryGetSlot(Key(instances[i]), out uint slot)) continue;
                        frame.WriteBytes(cls.index, (uint)(c + 1), slot, bytes.AsReadOnlySpan().Slice(i * size, size));
                    }
                }
            }

            _gone.Clear();
            foreach (var kv in _live)
                if (kv.Value != _capture) _gone.Add(kv.Key);
            foreach (var key in _gone)
            {
                _live.Remove(key);
                frame.Despawn(key);
            }
            Captured?.Invoke(frame);
        }
    }
}
