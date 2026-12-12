// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.Replay
{
    /// <summary>A recorded game event delivered during playback.</summary>
    public struct ReplayEventData
    {
        public ulong Key;
        public uint NameId;
        /// <summary>The event name when it was registered in this process, else null.</summary>
        public string Name;
        public byte[] Data;
        public double Time;
        /// <summary>Delivered while a seek skipped past it, not in real time.</summary>
        public bool FastForward;
        public ReplayProxy Proxy;
    }

    /// <summary>
    /// Plays a replay into proxy objects: from a file (read on a thread), from bytes,
    /// or straight from a live recorder. Nothing goes through the netcode.
    /// </summary>
    [AddComponentMenu("AGES/Replay/Replay Player")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayPlayer.png")]
    [HelpURL(ReplayDocs.Url)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // scratch buffer and live list outlive Play mode entry
    public sealed unsafe class ReplayPlayer : MonoBehaviour, IReplayBackend, IHotSwapParticipant
    {
        [Tooltip("Empty: defaults.")]
        public ReplayPlayerSettings settings;
        [Tooltip("Maps recorded classes to proxy prefabs. Empty: every object is a capsule.")]
        public ReplayProxyCatalog catalog;
        [Tooltip("Proxies are created under this transform. Empty: this object.")]
        public Transform proxyRoot;
        [Tooltip("Added to every recorded position (for side-by-side comparisons).")]
        public Vector3 worldOffset;
        [Tooltip("Play a replay asset when enabled.")]
        public ReplayAsset playOnEnable;
        [SerializeField, Tooltip("Playback speed."), Range(0.05f, 16f)] float speed = 1f;
        [SerializeField, Tooltip("Start again at the end.")] bool loop;
        [Tooltip("Advance with Time.deltaTime in Update. Turn off to drive Step() yourself.")]
        public bool autoUpdate = true;

        public event Action<ReplayProxy> ObjectSpawned;
        public event Action<ReplayProxy> ObjectDespawned;
        public event Action<ReplayEventData> ReplayEvent;
        public event Action<ReplayPlaybackState> StateChanged;
        /// <summary>Markers, keyframes or the file info became available or changed.</summary>
        public event Action TimelineChanged;

        sealed class ClassCache
        {
            public ulong key;
            public string name;
            public AgesReplayChannelDesc[] channels;
            public int transformChannel = -1;
        }

        struct SampleRange
        {
            public uint classIndex, channel;
            public int start, count;
        }

        NativePlayer _native;
        ReplayFileReader _reader;
        ReplayRecorder _attached;
        string _sourceName;
        AgesReplayPlayerState _state;
        ReplayPlaybackState _reported = ReplayPlaybackState.NoSource;
        bool _playing, _hasState;
        int _timelineStamp;
        double _timelineDuration = -1;

        readonly Dictionary<uint, ReplayProxy> _bySlot = new Dictionary<uint, ReplayProxy>();
        readonly Dictionary<ulong, ReplayProxy> _byKey = new Dictionary<ulong, ReplayProxy>();
        readonly Dictionary<uint, ClassCache> _classes = new Dictionary<uint, ClassCache>();
        readonly Dictionary<GameObject, Stack<ReplayProxy>> _pool = new Dictionary<GameObject, Stack<ReplayProxy>>();
        readonly List<AgesReplayReadRequest> _requests = new List<AgesReplayReadRequest>();
        readonly HashSet<uint> _inFlight = new HashSet<uint>();
        readonly List<double> _keyframes = new List<double>();
        readonly List<ReplayMarker> _markers = new List<ReplayMarker>();

        NativeList<AgesReplayChange> _changes;
        NativeList<AgesReplayEventOut> _events;
        NativeList<uint> _sampleSlots;
        NativeList<AgesTransform> _samples;
        readonly List<SampleRange> _ranges = new List<SampleRange>();
        TransformAccessArray _transforms;
        bool _setDirty = true;
        GameObject _fallbackPrefab, _inactive;

        public bool HasSource => _native != null;
        public NativePlayer Native => _native;
        public string SourceName => _sourceName;
        public ReplayPlaybackState State => _hasState ? (ReplayPlaybackState)_state.state : ReplayPlaybackState.NoSource;
        public double Time => _hasState ? _state.time_s : 0;
        public double StartTime => _hasState ? _state.start_s : 0;
        public double Duration => _hasState ? _state.duration_s : 0;
        public double EndTime => StartTime + Duration;
        public double BufferedUntil => _hasState ? _state.buffered_until_s : 0;
        public uint Tick => _hasState ? _state.tick : 0;
        public uint SegmentIndex => _hasState ? _state.segment_index : 0;
        public bool IsLive => _hasState && (_state.flags & AgesReplayH.AGES_REPLAY_PSTATEF_LIVE) != 0;
        public bool IsPlaying => _playing;
        /// <summary>True while a seek or a read is outstanding.</summary>
        public bool IsBusy => State == ReplayPlaybackState.Loading || State == ReplayPlaybackState.Seeking ||
                              State == ReplayPlaybackState.WaitingData;
        public int ProxyCount => _bySlot.Count;
        public IEnumerable<ReplayProxy> Proxies => _bySlot.Values;
        public long BytesRead => _reader?.BytesRead ?? 0;
        public IReadOnlyList<double> KeyframeTimes => _keyframes;
        public IReadOnlyList<ReplayMarker> Markers => _markers;
        Transform Root => proxyRoot != null ? proxyRoot : transform;

        public float Speed
        {
            get => speed;
            set => speed = Mathf.Clamp(value, 0.05f, 16f);
        }

        public bool Loop
        {
            get => loop;
            set
            {
                if (loop == value) return;
                loop = value;
                if (_native != null) Reopen(); // the flag is fixed when the native player is created
            }
        }

        byte[] _memory;
        string _path;

        public bool TryGetProxy(ulong key, out ReplayProxy proxy) => _byKey.TryGetValue(key, out proxy);

        // ---- sources ----------------------------------------------------------

        /// <summary>Plays a file, reading it on a thread. The file may still be being written.</summary>
        public void Open(string path)
        {
            Close();
            _path = Path.GetFullPath(path);
            _reader = new ReplayFileReader(_path);
            Create(AgesReplayH.AGES_REPLAY_SOURCE_REQUESTS, default);
            _sourceName = Path.GetFileName(_path);
            Refresh();
        }

        /// <summary>Plays a replay held in memory. The library keeps its own copy.</summary>
        public void Open(byte[] data, string sourceName = "memory")
        {
            Close();
            _memory = data ?? throw new ArgumentNullException(nameof(data));
            Create(AgesReplayH.AGES_REPLAY_SOURCE_MEMORY, default);
            _native.SetSourceMemory(data);
            _sourceName = sourceName;
            Refresh();
        }

        public void Open(ReplayAsset asset) => Open(asset.Bytes, asset.name);

        /// <summary>Reads a live recorder's retained window (kill-cam, instant replay).</summary>
        public void Open(ReplayRecorder recorder)
        {
            if (recorder == null || !recorder.IsRecording) throw new InvalidOperationException("the recorder is not recording");
            Close();
            _attached = recorder;
            Create(AgesReplayH.AGES_REPLAY_SOURCE_RECORDER, recorder.Native.Handle);
            _sourceName = recorder.name + " (live)";
            Refresh();
        }

        void Create(uint source, AgesReplayRecorder recorder)
        {
            var s = settings;
            uint flags = (loop ? AgesReplayH.AGES_REPLAY_PLAYF_LOOP : 0u) |
                         (s != null && !s.interpolate ? AgesReplayH.AGES_REPLAY_PLAYF_NO_INTERP : 0u) |
                         (s != null && s.strictVersion ? AgesReplayH.AGES_REPLAY_PLAYF_STRICT_VERSION : 0u);
            _native = new NativePlayer(new AgesReplayPlayerDesc
            {
                source = source,
                flags = flags,
                recorder = recorder,
                source_size = 0, // unknown: a file may still be growing
                memory_budget_bytes = (ulong)(s != null ? s.memoryBudgetMiB : 128) << 20,
                buffer_ahead_s = s != null ? s.bufferAhead : 5,
                max_fast_forward_ms = s != null ? s.fastForwardBudgetMs : 8,
                game_protocol = (uint)(s != null ? s.gameProtocol : 0),
            });
            HotSwap.Add(this);
        }

        void Reopen()
        {
            double at = Time;
            bool playing = _playing;
            if (_attached != null) Open(_attached);
            else if (_memory != null) Open(_memory, _sourceName);
            else Open(_path);
            Seek(at);
            _playing = playing;
        }

        /// <summary>Releases the source and removes every proxy.</summary>
        public void Close()
        {
            HotSwap.Remove(this);
            _native?.Dispose();
            _native = null;
            _reader?.Dispose();
            _reader = null;
            _attached = null;
            _memory = null;
            _path = null;
            _sourceName = null;
            _inFlight.Clear();
            _classes.Clear();
            _keyframes.Clear();
            _markers.Clear();
            _timelineDuration = -1;
            _hasState = false;
            _playing = false;
            ReleaseAll();
            ReportState();
        }

        // ---- transport -------------------------------------------------------

        public void Play()
        {
            if (_native == null) return;
            if (State == ReplayPlaybackState.Ended) Seek(StartTime);
            _playing = true;
        }

        public void Pause() => _playing = false;

        public void Seek(double time)
        {
            if (_native == null) return;
            Applied(_native.Seek(time), "seek");
        }

        public void JumpToLive()
        {
            if (_native == null) return;
            Applied(_native.JumpToLive(), "jump_to_live");
            _playing = true;
        }

        void OnEnable()
        {
            _changes = new NativeList<AgesReplayChange>(64, Allocator.Persistent);
            _events = new NativeList<AgesReplayEventOut>(16, Allocator.Persistent);
            _sampleSlots = new NativeList<uint>(64, Allocator.Persistent);
            _samples = new NativeList<AgesTransform>(64, Allocator.Persistent);
            if (playOnEnable != null && Application.isPlaying)
            {
                Open(playOnEnable);
                Play();
            }
        }

        void OnDisable()
        {
            Close();
            if (_changes.IsCreated) _changes.Dispose();
            if (_events.IsCreated) _events.Dispose();
            if (_sampleSlots.IsCreated) _sampleSlots.Dispose();
            if (_samples.IsCreated) _samples.Dispose();
            if (_transforms.isCreated) _transforms.Dispose();
        }

        void OnDestroy()
        {
            foreach (var stack in _pool.Values)
                while (stack.Count > 0)
                {
                    var p = stack.Pop();
                    if (p != null) Destroy(p.gameObject);
                }
            _pool.Clear();
            if (_fallbackPrefab != null) Destroy(_fallbackPrefab);
            if (_inactive != null) Destroy(_inactive);
        }

        void Update()
        {
            if (autoUpdate) Step(UnityEngine.Time.deltaTime);
        }

        /// <summary>Serves reads, moves the playhead by dt (scaled by Speed while playing) and updates the proxies.</summary>
        public void Step(float dt)
        {
            if (_native == null) return;
            if (_attached != null && !_attached.IsRecording) _playing = false;
            Serve();
            double step = _playing && State != ReplayPlaybackState.Seeking ? Math.Max(0, dt) * speed : 0;
            Applied(_native.Advance(step), "advance");
        }

        void Serve()
        {
            if (_reader == null) return;
            while (_reader.Results.TryDequeue(out var result))
            {
                if (!_inFlight.Remove(result.id)) continue; // dropped by a hot-swap
                _native.Provide(result.id, result.data, result.length);
            }
            _native.GetRequests(_requests);
            foreach (var r in _requests)
                if (_inFlight.Add(r.id))
                    _reader.Request(r.id, r.offset, r.size);
        }

        void Applied(int result, string what)
        {
            if (result < 0)
            {
                Refresh();
                if (State != ReplayPlaybackState.Failed) AgesCore.Check(result, what);
                _playing = false;
                return;
            }
            _state = _native.State();
            _hasState = true;
            Serve();
            _native.Changes(_changes);
            ApplyChanges();
            _native.Events(_events);
            DispatchEvents();
            if (State == ReplayPlaybackState.Ended && result == AgesReplayH.AGES_REPLAY_ENDED) _playing = false;
            RefreshTimeline();
            Sample();
            ReportState();
        }

        /// <summary>Re-reads the player's state without moving it.</summary>
        void Refresh()
        {
            if (_native == null) return;
            _state = _native.State();
            _hasState = true;
            ReportState();
        }

        void ReportState()
        {
            var now = State;
            if (now == _reported) return;
            _reported = now;
            StateChanged?.Invoke(now);
        }

        void RefreshTimeline()
        {
            if (State == ReplayPlaybackState.Loading || State == ReplayPlaybackState.Failed) return;
            // A live source grows; reading its markers every frame would be wasted work.
            if (_timelineDuration >= 0 && Duration - _timelineDuration < 0.5) return;
            _native.KeyframeTimes(_keyframes);
            _native.Markers(_markers);
            if (_keyframes.Count == 0) return;
            _timelineDuration = Duration;
            _timelineStamp++;
            TimelineChanged?.Invoke();
        }

        /// <summary>The recorded payload of a marker, or null while it hasn't been read from the file.</summary>
        public byte[] ReadMarkerData(uint index) => _native?.MarkerData(index);

        /// <summary>The file's header information, once loaded.</summary>
        public bool TryGetInfo(out AgesReplayInfo info)
        {
            info = default;
            return _native != null && _native.TryGetInfo(out info);
        }

        public string HeaderString(uint index) => _native?.Text(AgesReplayH.AGES_REPLAY_TEXT_HEADER_STRING, index);

        // ---- changes --------------------------------------------------------

        ClassCache Class(uint index)
        {
            if (_classes.TryGetValue(index, out var c)) return c;
            if (!_native.TryGetClass(index, out var info, out var channels)) return null;
            c = new ClassCache
            {
                key = info.class_key,
                name = _native.Text(AgesReplayH.AGES_REPLAY_TEXT_CLASS_NAME, index) ?? "",
                channels = channels,
            };
            for (int i = 0; i < channels.Length; i++)
                if (channels[i].kind == AgesReplayH.AGES_REPLAY_CHANNEL_TRANSFORM)
                {
                    c.transformChannel = i;
                    break;
                }
            _classes.Add(index, c);
            return c;
        }

        void ApplyChanges()
        {
            for (int i = 0; i < _changes.Length; i++)
            {
                var change = _changes[i];
                if (change.kind == AgesReplayH.AGES_REPLAY_CHANGE_DESPAWN)
                {
                    if (_bySlot.TryGetValue(change.slot, out var gone) && gone.Key == change.key) Release(gone);
                    continue;
                }
                var cls = Class(change.class_index);
                if (cls == null) continue;
                if (change.kind == AgesReplayH.AGES_REPLAY_CHANGE_SPAWN)
                {
                    if (_bySlot.TryGetValue(change.slot, out var stale)) Release(stale);
                    var proxy = Acquire(cls);
                    proxy.Bind(this, change, cls.key, cls.name);
                    _bySlot[change.slot] = proxy;
                    _byKey[change.key] = proxy;
                    proxy.name = $"{cls.name} [{change.key}]";
                    proxy.gameObject.SetActive(true);
                    _setDirty = true;
                    Deliver(proxy, cls, change.channel_mask);
                    ObjectSpawned?.Invoke(proxy);
                }
                else if (_bySlot.TryGetValue(change.slot, out var proxy))
                {
                    Deliver(proxy, cls, change.channel_mask);
                }
            }
        }

        void Deliver(ReplayProxy proxy, ClassCache cls, uint mask)
        {
            if (proxy.Receivers == null || proxy.Receivers.Length == 0) return;
            for (int c = 0; c < cls.channels.Length; c++)
            {
                if ((mask & (1u << c)) == 0 || cls.channels[c].kind == AgesReplayH.AGES_REPLAY_CHANNEL_TRANSFORM) continue;
                if (!TryReadValue(proxy.Slot, (uint)c, out var data)) continue;
                foreach (var receiver in proxy.Receivers) receiver.OnReplayChannel(cls.channels[c].name_id, data);
            }
        }

        static byte[] s_Value = new byte[4096];

        /// <summary>The last applied value of a channel; the span is valid until the next call.</summary>
        public bool TryReadValue(uint slot, uint channel, out ReadOnlySpan<byte> value)
        {
            value = default;
            if (_native == null) return false;
            fixed (byte* p = s_Value)
            {
                int r = _native.ReadValue(slot, channel, p, s_Value.Length, out int size);
                if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                {
                    s_Value = new byte[Mathf.NextPowerOfTwo(size)];
                    return TryReadValue(slot, channel, out value);
                }
                if (r < 0) return false;
                value = new ReadOnlySpan<byte>(s_Value, 0, size);
                return true;
            }
        }

        void DispatchEvents()
        {
            if (ReplayEvent == null) return;
            for (int i = 0; i < _events.Length; i++)
            {
                var e = _events[i];
                var data = new byte[e.size];
                if (e.size > 0)
                    fixed (byte* p = data) UnsafeUtility.MemCpy(p, e.data, e.size);
                _bySlot.TryGetValue(e.slot, out var proxy);
                ReplayEvent.Invoke(new ReplayEventData
                {
                    Key = e.key,
                    NameId = e.name_id,
                    Name = ReplayEventNames.Find(e.name_id),
                    Data = data,
                    Time = e.time_s,
                    FastForward = (e.flags & AgesReplayH.AGES_REPLAY_EVOUTF_FAST_FORWARD) != 0,
                    Proxy = proxy,
                });
            }
        }

        // ---- proxies --------------------------------------------------------

        GameObject Prefab(ClassCache cls)
        {
            var prefab = catalog != null ? catalog.Find(cls.key, cls.name) : null;
            if (prefab == null && catalog != null) prefab = catalog.fallback;
            if (prefab != null) return prefab;
            if (_fallbackPrefab == null)
            {
                _fallbackPrefab = GameObject.CreatePrimitive(PrimitiveType.Capsule);
                Destroy(_fallbackPrefab.GetComponent<Collider>());
                _fallbackPrefab.name = "Replay proxy";
                _fallbackPrefab.SetActive(false);
                _fallbackPrefab.transform.SetParent(transform, false);
            }
            return _fallbackPrefab;
        }

        ReplayProxy Acquire(ClassCache cls)
        {
            var prefab = Prefab(cls);
            if (_pool.TryGetValue(prefab, out var stack))
                while (stack.Count > 0)
                {
                    var pooled = stack.Pop();
                    if (pooled != null) return pooled;
                }
            // Instantiate under an inactive parent so no OnEnable runs before ReplayProxy is on it.
            if (_inactive == null)
            {
                _inactive = new GameObject("Replay proxy staging") { hideFlags = HideFlags.HideAndDontSave };
                _inactive.SetActive(false);
            }
            var go = Instantiate(prefab, _inactive.transform);
            if (!go.TryGetComponent<ReplayProxy>(out var proxy)) proxy = go.AddComponent<ReplayProxy>();
            proxy.Prefab = prefab;
            foreach (var body in go.GetComponentsInChildren<Rigidbody>(true)) body.isKinematic = true;
            go.SetActive(false);
            go.transform.SetParent(Root, false);
            return proxy;
        }

        void Release(ReplayProxy proxy)
        {
            ObjectDespawned?.Invoke(proxy);
            _bySlot.Remove(proxy.Slot);
            if (_byKey.TryGetValue(proxy.Key, out var current) && current == proxy) _byKey.Remove(proxy.Key);
            _setDirty = true;
            if (proxy == null) return;
            proxy.gameObject.SetActive(false);
            if (!_pool.TryGetValue(proxy.Prefab, out var stack)) _pool[proxy.Prefab] = stack = new Stack<ReplayProxy>();
            stack.Push(proxy);
        }

        void ReleaseAll()
        {
            var all = new List<ReplayProxy>(_bySlot.Values);
            foreach (var p in all)
                if (p != null) Release(p);
            _bySlot.Clear();
            _byKey.Clear();
            _setDirty = true;
        }

        // ---- transforms ------------------------------------------------------

        void RebuildSet()
        {
            _setDirty = false;
            var proxies = new List<ReplayProxy>(_bySlot.Values);
            proxies.RemoveAll(p => p == null || !_classes.TryGetValue(ClassIndexOf(p), out var c) || c.transformChannel < 0);
            proxies.Sort((a, b) =>
            {
                int c = ClassIndexOf(a).CompareTo(ClassIndexOf(b));
                return c != 0 ? c : a.Slot.CompareTo(b.Slot);
            });
            _ranges.Clear();
            _sampleSlots.Clear();
            var transforms = new Transform[proxies.Count];
            for (int i = 0; i < proxies.Count; i++)
            {
                uint cls = ClassIndexOf(proxies[i]);
                _sampleSlots.Add(proxies[i].Slot);
                transforms[i] = proxies[i].transform;
                // Ranges are also the job split, so cap their length.
                if (_ranges.Count > 0 && _ranges[_ranges.Count - 1].classIndex == cls && _ranges[_ranges.Count - 1].count < 256)
                {
                    var r = _ranges[_ranges.Count - 1];
                    r.count++;
                    _ranges[_ranges.Count - 1] = r;
                }
                else
                    _ranges.Add(new SampleRange { classIndex = cls, channel = (uint)_classes[cls].transformChannel, start = i, count = 1 });
            }
            _samples.Resize(proxies.Count, NativeArrayOptions.UninitializedMemory);
            if (_transforms.isCreated) _transforms.Dispose();
            _transforms = new TransformAccessArray(transforms);
        }

        readonly Dictionary<ulong, uint> _classIndexByKey = new Dictionary<ulong, uint>();

        uint ClassIndexOf(ReplayProxy p)
        {
            if (_classIndexByKey.TryGetValue(p.ClassKey, out var i) && _classes.TryGetValue(i, out var c) && c.key == p.ClassKey) return i;
            foreach (var pair in _classes)
                if (pair.Value.key == p.ClassKey)
                {
                    _classIndexByKey[p.ClassKey] = pair.Key;
                    return pair.Key;
                }
            return uint.MaxValue;
        }

        void Sample()
        {
            if (_setDirty) RebuildSet();
            if (_sampleSlots.Length == 0) return;
            var ranges = new NativeArray<SampleRange>(_ranges.Count, Allocator.TempJob);
            for (int i = 0; i < _ranges.Count; i++) ranges[i] = _ranges[i];
            var results = new NativeArray<int>(_ranges.Count, Allocator.TempJob);
            var sample = new SampleJob
            {
                player = _native.Handle,
                ranges = ranges,
                slots = _sampleSlots.AsArray(),
                output = _samples.AsArray(),
                results = results,
            }.Schedule(_ranges.Count, 1);
            new ApplyJob { samples = _samples.AsArray(), offset = worldOffset }.Schedule(_transforms, sample).Complete();
            int bad = 0;
            for (int i = 0; i < results.Length; i++) bad = Math.Min(bad, results[i]);
            ranges.Dispose();
            results.Dispose();
            AgesCore.Check(bad, "sample_channel");
        }

        // Burst compiled: sample_channel takes its ages_view by pointer (ARCHITECTURE section 4).
        [BurstCompile]
        struct SampleJob : IJobParallelFor
        {
            public AgesReplayPlayer player;
            [ReadOnly] public NativeArray<SampleRange> ranges;
            [ReadOnly] public NativeArray<uint> slots;
            [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> output;
            public NativeArray<int> results;

            public void Execute(int i)
            {
                var r = ranges[i];
                ref var slot = ref ReplayShared.Slot.Data;
                var view = new AgesView
                {
                    data = (AgesTransform*)output.GetUnsafePtr() + r.start,
                    count = (ulong)r.count,
                    stride = (uint)sizeof(AgesTransform),
                };
                results[i] = slot.api.sample_channel(slot.ctx, player, r.classIndex, r.channel,
                                                     (uint*)slots.GetUnsafeReadOnlyPtr() + r.start, (uint)r.count, &view);
            }
        }

        [BurstCompile]
        struct ApplyJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<AgesTransform> samples;
            public Vector3 offset;

            public void Execute(int i, TransformAccess t)
            {
                if (!t.isValid) return;
                var s = samples[i];
                t.SetPositionAndRotation(new Vector3(s.pos.x + offset.x, s.pos.y + offset.y, s.pos.z + offset.z),
                                         new Quaternion(s.rot.x, s.rot.y, s.rot.z, s.rot.w));
                t.localScale = new Vector3(s.scale.x, s.scale.y, s.scale.z);
            }
        }

        // ---- hot-swap --------------------------------------------------------

        string IHotSwapParticipant.SystemName => ReplaySystem.Name;

        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api) => true; // nothing is registered by the host

        void IHotSwapParticipant.OnSwapped(in AgesSwapReport report)
        {
            // The new image re-issues requests; answers to the old ones are stale.
            _inFlight.Clear();
        }
    }
}
