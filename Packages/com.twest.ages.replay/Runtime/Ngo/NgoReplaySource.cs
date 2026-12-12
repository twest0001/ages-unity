// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Netcode;
using Unity.Netcode.Components;
using UnityEngine;

namespace Ages.Replay.Ngo
{
    /// <summary>
    /// Records every spawned NetworkObject: transform and NetworkVariables, at most one frame
    /// per rendered frame, when a network tick fired in it. On a server or host this is "what happened"; on a client, "what I saw".
    /// </summary>
    [DefaultExecutionOrder(32000)] // capture after the frame's other Update and LateUpdate calls
    [AddComponentMenu("AGES/Replay/NGO Replay Source")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayRecorder.png")]
    [HelpURL("Packages/com.twest.ages.replay/Documentation~/index.md")]
    public sealed class NgoReplaySource : MonoBehaviour, IReplayClockSource
    {
        [Tooltip("Empty: NetworkManager.Singleton.")]
        public NetworkManager networkManager;

        [Tooltip("The largest NetworkVariable block one behaviour may record."), Min(16)]
        public int maxVarBytes = 1024;

        [Tooltip("A position jump larger than this in one tick is not interpolated; 0 = never."), Min(0)]
        public float teleportDistance = 5f;

        sealed class Tracked
        {
            public NetworkObject obj;
            public ulong id;
            public uint classIndex, slot;
            public List<NetworkBehaviour> behaviours;
            public Vector3 lastPosition;
            public bool seen;
        }

        readonly Dictionary<ulong, Tracked> _tracked = new Dictionary<ulong, Tracked>();
        readonly List<ulong> _gone = new List<ulong>();
        readonly List<NetworkObject> _sorted = new List<NetworkObject>();
        readonly HashSet<Type> _oversize = new HashSet<Type>();
        Action<double, uint> _tick;
        NetworkManager _manager;
        bool _subscribed, _due;
        uint _dueTick;

        NetworkManager Manager => networkManager != null ? networkManager : NetworkManager.Singleton;

        public bool DrivesTicks => Manager != null;

        void OnEnable() { }

        public void BeginRecording(ReplayClassRegistry classes)
        {
            _tracked.Clear();
            _oversize.Clear();
        }

        public void EndRecording() => _tracked.Clear();

        public void StartClock(Action<double, uint> tick)
        {
            _tick = tick;
            _due = false;
            _manager = Manager;
            if (_manager.NetworkTickSystem != null && _manager.IsListening) Subscribe();
            else
            {
                _manager.OnServerStarted += Subscribe;
                _manager.OnClientStarted += Subscribe;
            }
        }

        void Subscribe()
        {
            if (_subscribed || _manager == null || _manager.NetworkTickSystem == null) return;
            _manager.NetworkTickSystem.Tick += OnTick;
            _subscribed = true;
        }

        public void StopClock()
        {
            if (_manager != null)
            {
                _manager.OnServerStarted -= Subscribe;
                _manager.OnClientStarted -= Subscribe;
                if (_subscribed && _manager.NetworkTickSystem != null) _manager.NetworkTickSystem.Tick -= OnTick;
            }
            _subscribed = false;
            _tick = null;
        }

        void OnTick()
        {
            if (!_manager.IsListening) return;
            var time = _manager.IsServer ? _manager.NetworkTickSystem.ServerTime : _manager.NetworkTickSystem.LocalTime;
            _dueTick = (uint)time.Tick;
            _due = true;
        }

        // A tick is recorded at the end of the frame it fired in, stamped with that frame's game time. The tick's
        // own time is on the network clock, which does not step with the frames that move the objects: samples
        // stamped with it are unevenly spaced and stutter when played slowly. Unreal's replay recorder also stamps
        // each frame with the time the world advanced by (FReplayHelper::TickRecording).
        void LateUpdate()
        {
            if (!_due || _tick == null) return;
            _due = false;
            _tick(Time.timeAsDouble, _dueTick);
        }

        public void Capture(ReplayFrameWriter frame)
        {
            var manager = Manager;
            if (manager == null || manager.SpawnManager == null) return;
            foreach (var t in _tracked.Values) t.seen = false;

            _sorted.Clear();
            foreach (var o in manager.SpawnManager.SpawnedObjectsList)
                if (o != null) _sorted.Add(o);
            _sorted.Sort((a, b) => a.NetworkObjectId.CompareTo(b.NetworkObjectId)); // parents first, and a stable file

            // Despawns first: an id reused for another object must not look alive.
            foreach (var o in _sorted)
                if (_tracked.TryGetValue(o.NetworkObjectId, out var t) && t.obj == o) t.seen = true;
            _gone.Clear();
            foreach (var t in _tracked.Values)
                if (!t.seen) _gone.Add(t.id);
            foreach (var id in _gone)
            {
                frame.Despawn(Key(id));
                _tracked.Remove(id);
            }

            foreach (var o in _sorted)
            {
                bool spawned = false;
                if (!_tracked.TryGetValue(o.NetworkObjectId, out var t))
                {
                    t = Spawn(frame, o);
                    spawned = true;
                }
                Write(frame, t, spawned);
            }
        }

        /// <summary>The replay key of a NetworkObjectId (keys must be nonzero).</summary>
        public static ulong Key(ulong networkObjectId) => networkObjectId + 1;

        Tracked Spawn(ReplayFrameWriter frame, NetworkObject o)
        {
            ulong classKey = o.PrefabIdHash;
            if (!frame.Classes.TryGet(classKey, out var entry))
            {
                frame.Classes.Register(classKey, o.name.Replace("(Clone)", "").Trim(),
                                       NgoVariableCache.BuildLayout(o.gameObject, maxVarBytes));
                frame.Classes.TryGet(classKey, out entry);
            }
            ulong parent = 0;
            var up = o.transform.parent != null ? o.transform.parent.GetComponentInParent<NetworkObject>() : null;
            if (up != null && _tracked.ContainsKey(up.NetworkObjectId)) parent = Key(up.NetworkObjectId);
            var t = new Tracked
            {
                obj = o,
                id = o.NetworkObjectId,
                classIndex = entry.Index,
                slot = frame.Spawn(Key(o.NetworkObjectId), entry.Index, (uint)o.OwnerClientId, parent),
                behaviours = NgoVariableCache.RecordedBehaviours(o.gameObject),
                lastPosition = o.transform.position,
            };
            _tracked.Add(t.id, t);
            return t;
        }

        unsafe void Write(ReplayFrameWriter frame, Tracked t, bool spawned)
        {
            var tr = t.obj.transform;
            var value = ReplayFrameWriter.ToAges(tr);
            var position = tr.position;
            bool teleport = spawned || (teleportDistance > 0 && (position - t.lastPosition).sqrMagnitude > teleportDistance * teleportDistance);
            t.lastPosition = position;
            frame.WriteTransform(t.classIndex, 0, t.slot, value, teleport);

            var layout = frame.Classes[t.classIndex].Layout;
            for (int i = 0; i < t.behaviours.Count && i + 1 < layout.Count; i++)
            {
                var behaviour = t.behaviours[i];
                if (behaviour == null) continue;
                var writer = new FastBufferWriter(Math.Min(256, maxVarBytes), Allocator.Temp, layout[i + 1].size);
                try
                {
                    foreach (var field in NgoVariableCache.FieldsOf(behaviour.GetType()))
                        ((NetworkVariableBase)field.GetValue(behaviour))?.WriteField(writer);
                    frame.WriteBytes(t.classIndex, (uint)i + 1, t.slot, new ReadOnlySpan<byte>(writer.GetUnsafePtr(), writer.Length));
                }
                catch (OverflowException)
                {
                    if (_oversize.Add(behaviour.GetType()))
                        Debug.LogWarning($"[ages:replay] the NetworkVariables of {behaviour.GetType().Name} are larger than " +
                                         $"{layout[i + 1].size} bytes and are not recorded; raise Max Var Bytes or mark fields [ReplayIgnore]", this);
                }
                finally { writer.Dispose(); }
            }
        }
    }
}
