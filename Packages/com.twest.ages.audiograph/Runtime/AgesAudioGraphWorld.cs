// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Audiograph
{
    /// <summary>
    /// Owns everything the audiograph library holds for the scene: registered
    /// graphs and buffers, instances and their shim voices. Delivers events once
    /// per frame, positions spatial voices and runs the audio fence around a hot
    /// swap. Made on first use; one per process.
    /// </summary>
    [DefaultExecutionOrder(-300)]
    [AddComponentMenu("AGES/Audio Graph/Audio Graph World")]
    [Icon("Packages/com.twest.ages.audiograph/Editor/Icons/AudioWorld.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/audiograph/DESIGN.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesAudioGraphWorld : MonoBehaviour, IHotSwapParticipant, IHotSwapFence
    {
        sealed class Pcm
        {
            public AgesAudioBuffer asset;
            public NativeArray<float> samples;
            public uint channels, rate;
        }

        static AgesAudioGraphWorld s_Instance;

        /// <summary>The scene's world, made now if there is none.</summary>
        public static AgesAudioGraphWorld Instance
        {
            get
            {
                if (s_Instance != null) return s_Instance;
                var found = FindAnyObjectByType<AgesAudioGraphWorld>();
                if (found == null) found = new GameObject("AGES Audio Graph World").AddComponent<AgesAudioGraphWorld>();
                found.Attach();
                return found;
            }
        }

        public static AgesAudioGraphWorld Existing => s_Instance;

        [Tooltip("Keep this world and its voices across scene loads.")]
        [SerializeField] bool persistAcrossScenes;

        readonly Dictionary<ulong, byte[]> _graphBlobs = new Dictionary<ulong, byte[]>();
        readonly Dictionary<ulong, AgesAudioGraph> _graphs = new Dictionary<ulong, AgesAudioGraph>();
        readonly Dictionary<ulong, Pcm> _buffers = new Dictionary<ulong, Pcm>();
        readonly Dictionary<int, AgesVoice> _voices = new Dictionary<int, AgesVoice>();
        readonly List<(AgesVoice voice, Transform at)> _spatial = new List<(AgesVoice, Transform)>();
        readonly ShimEvent[] _events = new ShimEvent[256];

        bool _attached;
        uint _reserve;
        AudioListener _listener;
        bool _warnedDropped;

        public int SampleRate { get; private set; }
        public int OutputChannels { get; private set; }
        public int DspFrames { get; private set; }
        /// <summary>The longest gap any voice had during the last hot swap, in ms (0 = none).</summary>
        public float LastSwapUnderrunMs { get; private set; }
        public IReadOnlyCollection<AgesVoice> Voices => _voices.Values;
        public bool IsAttached => _attached;

        /// <summary>The audio device changed: every voice was freed and must be started again.</summary>
        public event Action ConfigurationChanged;
        public event Action<AgesSwapReport> Swapped;

        string IHotSwapParticipant.SystemName => AudioGraphSystem.Name;

        ref AgesAgApi Api => ref AudioGraphSystem.Handle.Api;
        void* Context => AudioGraphSystem.Handle.Context;

        void Awake()
        {
            if (s_Instance != null && s_Instance != this)
            {
                Debug.LogWarning("[ages] a second Audio Graph World was removed", this);
                Destroy(this);
                return;
            }
            if (persistAcrossScenes && Application.isPlaying) DontDestroyOnLoad(gameObject);
        }

        void OnEnable() => Attach();
        void OnDisable() => Shutdown();

        /// <summary>Open the library and connect the shim to it.</summary>
        public void Attach()
        {
            if (_attached || (s_Instance != null && s_Instance != this)) return;
            if (AudioShim.ages_ag_shim_version() != AudioShim.Version)
                throw new InvalidOperationException("AudioPluginAgesGraph does not match this package; rebuild it with scripts/build_ag_shim.sh");
            var handle = AudioGraphSystem.Open();
            s_Instance = this;
            _attached = true;
            AudioShim.ages_ag_shim_reset(); // voices a reloaded scripting domain left behind
            ReadConfiguration();
            AudioShim.ages_ag_shim_bind(handle.Desc->api, handle.Context);
            HotSwap.Add(this);
            AudioSettings.OnAudioConfigurationChanged += OnAudioConfigurationChanged;
        }

        /// <summary>Free every voice, graph and buffer. Call before closing the library.</summary>
        public void Shutdown()
        {
            if (!_attached) return;
            _attached = false;
            AudioSettings.OnAudioConfigurationChanged -= OnAudioConfigurationChanged;
            HotSwap.Remove(this);
            DestroyAllVoices();
            AudioShim.ages_ag_shim_bind(null, null);
            if (AudioGraphSystem.Handle.IsAttached)
            {
                foreach (var id in _graphBlobs.Keys) Api.graph_unregister(Context, id);
                foreach (var id in _buffers.Keys) Api.buffer_unregister(Context, id);
                ulong freed;
                Api.collect(Context, &freed);
            }
            _graphBlobs.Clear();
            _graphs.Clear();
            foreach (var pcm in _buffers.Values) pcm.samples.Dispose();
            _buffers.Clear();
            if (s_Instance == this) s_Instance = null;
        }

        void ReadConfiguration()
        {
            var config = AudioSettings.GetConfiguration();
            SampleRate = AudioSettings.outputSampleRate;
            DspFrames = Mathf.Max(64, config.dspBufferSize);
            OutputChannels = ChannelCount(AudioSettings.speakerMode);
            long recommended = AudioGraphSystem.Query("fence_reserve_frames", 4096);
            _reserve = (uint)Math.Max(4L * DspFrames, recommended * SampleRate / 48000);
        }

        public static int ChannelCount(AudioSpeakerMode mode)
        {
            switch (mode)
            {
                case AudioSpeakerMode.Mono: return 1;
                case AudioSpeakerMode.Quad: return 4;
                case AudioSpeakerMode.Surround: return 5;
                case AudioSpeakerMode.Mode5point1: return 6;
                case AudioSpeakerMode.Mode7point1: return 8;
                default: return 2;
            }
        }

        void OnAudioConfigurationChanged(bool deviceWasChanged)
        {
            DestroyAllVoices();
            ReadConfiguration();
            ConfigurationChanged?.Invoke();
        }

        // ---- assets -----------------------------------------------------------

        /// <summary>Make a graph known to the library (again, if its asset was reimported).</summary>
        public void Register(AgesAudioGraph graph)
        {
            Attach();
            byte[] blob = graph.Blob;
            bool replace = _graphBlobs.TryGetValue(graph.Id, out var known);
            if (replace && ReferenceEquals(known, blob)) return;
            foreach (var buffer in graph.Buffers)
                if (buffer != null) Register(buffer);
            AgesCore.Check(RegisterGraph(Context, ref Api, graph.Id, blob,
                replace ? AgesAudiographH.AGES_AG_REGISTER_LIVE_UPDATE : 0u), $"graph_register({graph.name})");
            _graphBlobs[graph.Id] = blob;
            _graphs[graph.Id] = graph;
        }

        static int RegisterGraph(void* ctx, ref AgesAgApi api, ulong id, byte[] blob, uint flags)
        {
            fixed (byte* p = blob)
            {
                var view = new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 };
                return api.graph_register(ctx, id, view, flags);
            }
        }

        /// <summary>Make PCM known to the library; returns the id wave players use.</summary>
        public ulong Register(AgesAudioBuffer buffer)
        {
            Attach();
            ulong id = buffer.Id;
            if (_buffers.ContainsKey(id)) return id;
            long samples = buffer.Frames * buffer.Channels;
            if (samples <= 0) throw new InvalidOperationException($"{buffer.name}: no samples");
            var pcm = new Pcm
            {
                asset = buffer,
                samples = new NativeArray<float>(checked((int)samples), Allocator.Persistent),
                channels = (uint)buffer.Channels,
                rate = (uint)buffer.SampleRate,
            };
            try
            {
                buffer.CopyTo(pcm.samples);
                AgesCore.Check(RegisterBuffer(Context, ref Api, id, pcm), $"buffer_register({buffer.name})");
            }
            catch
            {
                pcm.samples.Dispose();
                throw;
            }
            _buffers[id] = pcm;
            return id;
        }

        static int RegisterBuffer(void* ctx, ref AgesAgApi api, ulong id, Pcm pcm)
        {
            var desc = new AgesAgBufferDesc
            {
                size = (uint)sizeof(AgesAgBufferDesc),
                version = AgesAudiographH.AGES_AG_BUFFER_DESC_VERSION,
                frames = pcm.samples.GetUnsafeReadOnlyPtr(),
                frame_count = (ulong)(pcm.samples.Length / (int)pcm.channels),
                channels = pcm.channels,
                sample_rate = pcm.rate,
                format = AgesAudiographH.AGES_AG_PCM_F32,
                flags = AgesAudiographH.AGES_AG_REGISTER_RETAIN,
            };
            return api.buffer_register(ctx, id, &desc);
        }

        // ---- voices -----------------------------------------------------------

        /// <summary>Create an instance of the graph and give it to the audio side.</summary>
        public AgesVoice CreateVoice(AgesAudioGraph graph, VoiceSettings settings)
        {
            Register(graph);
            var voice = new AgesVoice(this, graph, settings);
            var desc = new AgesAgInstanceDesc
            {
                size = (uint)sizeof(AgesAgInstanceDesc),
                version = AgesAudiographH.AGES_AG_INSTANCE_DESC_VERSION,
                graph_id = graph.Id,
                seed = settings.seed,
                sample_rate = (uint)SampleRate,
                flags = settings.play ? AgesAudiographH.AGES_AG_INSTANCE_PLAY : 0u,
            };
            AgesAgInstance instance;
            AgesCore.Check(Api.instance_create(Context, &desc, &instance), $"instance_create({graph.name})");
            // A bus voice renders in the mixer's layout (the library converts); a
            // source voice in the graph's own, which Unity then pans.
            int channels = settings.bus >= 0 ? OutputChannels : Mathf.Max(1, graph.Channels);
            var shim = new ShimVoiceDesc
            {
                size = (uint)sizeof(ShimVoiceDesc),
                version = 1,
                instance = instance,
                sample_rate = (uint)SampleRate,
                channels = (uint)channels,
                max_frames = (uint)DspFrames,
                reserve_frames = _reserve,
                bus = settings.bus,
                render_flags = AgesAudiographH.AGES_AG_RENDER_VALUES |
                               (settings.meters ? AgesAudiographH.AGES_AG_RENDER_METER : 0u),
            };
            int id = AudioShim.ages_ag_shim_voice_add(&shim);
            if (id <= 0)
            {
                Api.instance_destroy(Context, instance);
                AgesCore.Check(id, "ages_ag_shim_voice_add");
            }
            voice.Created(instance, id);
            _voices.Add(id, voice);
            return voice;
        }

        /// <summary>Let a graph with azimuth, elevation or distance inputs follow a transform.</summary>
        public void Follow(AgesVoice voice, Transform at)
        {
            if (at != null && (voice.Graph.HasRole(AgesAudiographH.AGES_AG_ROLE_AZIMUTH) ||
                               voice.Graph.HasRole(AgesAudiographH.AGES_AG_ROLE_ELEVATION) ||
                               voice.Graph.HasRole(AgesAudiographH.AGES_AG_ROLE_DISTANCE)))
                _spatial.Add((voice, at));
        }

        public void Destroy(AgesVoice voice)
        {
            if (voice == null || !voice.IsAlive || !_voices.Remove(voice.ShimId)) return;
            _spatial.RemoveAll(s => s.voice == voice);
            // Order matters: instance_destroy is MAIN-FENCED for the instance, and
            // voice_remove returns only once the audio thread is outside it.
            AudioShim.ages_ag_shim_voice_remove(voice.ShimId);
            Api.instance_destroy(Context, voice.Instance);
            voice.Gone();
        }

        void DestroyAllVoices()
        {
            foreach (var voice in new List<AgesVoice>(_voices.Values)) Destroy(voice);
        }

        internal void Post(AgesAgCommand command, AgesAudioGraph graph)
        {
            if (!_attached) return;
            int r = Api.instance_post(Context, &command, 1);
            if (r < 0) Debug.LogWarning($"[ages] {graph.name}: command {command.kind} refused: {AgesCore.ResultName(r)}", graph);
        }

        internal AgesAgInstanceInfo Info(AgesVoice voice)
        {
            var info = new AgesAgInstanceInfo
            {
                size = (uint)sizeof(AgesAgInstanceInfo),
                version = AgesAudiographH.AGES_AG_INSTANCE_INFO_VERSION,
            };
            if (_attached) Api.instance_info(Context, voice.Instance, &info);
            return info;
        }

        // ---- frame --------------------------------------------------------------

        void Update()
        {
            if (!_attached) return;
#if UNITY_EDITOR
            PushReimportedGraphs();
#endif
            DispatchEvents();
            Spatialise();
            ulong freed;
            Api.collect(Context, &freed);
        }

#if UNITY_EDITOR
        /// <summary>Does the library have the graph as the asset is now?</summary>
        public bool IsCurrent(AgesAudioGraph graph) =>
            _graphBlobs.TryGetValue(graph.Id, out var blob) && ReferenceEquals(blob, graph.Blob);

        // Edit while playing: a reimported graph reaches the voices that are playing it (LIVE_UPDATE).
        void PushReimportedGraphs()
        {
            List<AgesAudioGraph> changed = null;
            foreach (var pair in _graphs)
                if (pair.Value != null && pair.Value.Blob.Length > 0 &&
                    !ReferenceEquals(pair.Value.Blob, _graphBlobs[pair.Key]))
                    (changed ?? (changed = new List<AgesAudioGraph>())).Add(pair.Value);
            if (changed == null) return;
            foreach (var graph in changed)
                try { Register(graph); }
                catch (Exception e)
                {
                    _graphBlobs[graph.Id] = graph.Blob; // report once; the voices keep the old graph
                    Debug.LogException(e, graph);
                }
        }
#endif

        /// <summary>Hand the audio thread's events to the voices. Update does this.</summary>
        public void DispatchEvents()
        {
            uint n;
            do
            {
                fixed (ShimEvent* p = _events) n = AudioShim.ages_ag_shim_drain_events(p, (uint)_events.Length);
                for (int i = 0; i < n; i++)
                {
                    if (_events[i].kind == AgesAudiographH.AGES_AG_EVENT_DROPPED && !_warnedDropped)
                    {
                        _warnedDropped = true;
                        Debug.LogWarning($"[ages] audio graph commands were dropped ({_events[i].index}); post fewer per block");
                    }
                    if (!_voices.TryGetValue(_events[i].voice, out var voice)) continue;
                    try { voice.Receive(_events[i]); }
                    catch (Exception e) { Debug.LogException(e); }
                }
            } while (n == _events.Length);
        }

        void Spatialise()
        {
            if (_spatial.Count == 0) return;
            if (_listener == null || !_listener.isActiveAndEnabled) _listener = FindAnyObjectByType<AudioListener>();
            if (_listener == null) return;
            var ear = _listener.transform;
            var queries = new NativeArray<AgesAgListenerQuery>(_spatial.Count, Allocator.Temp);
            var results = new NativeArray<AgesAgListenerResult>(_spatial.Count, Allocator.Temp);
            var pose = new AgesTransform
            {
                rot = new AgesQuat { x = ear.rotation.x, y = ear.rotation.y, z = ear.rotation.z, w = ear.rotation.w },
                pos = new AgesVec3 { x = ear.position.x, y = ear.position.y, z = ear.position.z },
                scale = new AgesVec3 { x = 1, y = 1, z = 1 },
            };
            for (int i = 0; i < _spatial.Count; i++)
            {
                var at = _spatial[i].at;
                var p = at != null ? at.position : Vector3.zero;
                queries[i] = new AgesAgListenerQuery { listener = pose, source = new AgesVec3 { x = p.x, y = p.y, z = p.z } };
            }
            if (Api.listener_relative(Context, (AgesAgListenerQuery*)queries.GetUnsafeReadOnlyPtr(), (uint)queries.Length,
                    (AgesAgListenerResult*)results.GetUnsafePtr()) < 0)
                return;
            for (int i = 0; i < _spatial.Count; i++)
            {
                var voice = _spatial[i].voice;
                var inputs = voice.Graph.Inputs;
                for (int k = 0; k < inputs.Count; k++)
                {
                    if (inputs[k].type != AgesAudiographH.AGES_AG_TYPE_FLOAT) continue;
                    float value;
                    if (inputs[k].role == AgesAudiographH.AGES_AG_ROLE_AZIMUTH) value = results[i].azimuth * Mathf.Rad2Deg;
                    else if (inputs[k].role == AgesAudiographH.AGES_AG_ROLE_ELEVATION) value = results[i].elevation * Mathf.Rad2Deg;
                    else if (inputs[k].role == AgesAudiographH.AGES_AG_ROLE_DISTANCE) value = results[i].distance_m;
                    else continue;
                    Post(new AgesAgCommand
                    {
                        instance = voice.Instance, kind = AgesAudiographH.AGES_AG_CMD_SET, index = (uint)k,
                        type = AgesAudiographH.AGES_AG_TYPE_FLOAT,
                        bits = unchecked((uint)BitConverter.SingleToInt32Bits(value)),
                    }, voice.Graph);
                }
            }
        }

        // ---- hot swap -----------------------------------------------------------

        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api)
        {
            AgesAgApi table = *(AgesAgApi*)api;
            foreach (var pair in _buffers)
                if (RegisterBuffer(ctx, ref table, pair.Key, pair.Value) < 0) return false;
            foreach (var pair in _graphBlobs)
            {
                int r = RegisterGraph(ctx, ref table, pair.Key, pair.Value, 0);
                if (r >= 0) continue;
                Debug.LogWarning($"[ages] graph {_graphs[pair.Key].name} did not register into the new library: " +
                                 $"{AgesCore.ResultName(r)}. Reimport the graph.");
                return false;
            }
            return true;
        }

        bool IHotSwapFence.Fence(string system)
        {
            LastSwapUnderrunMs = 0;
            if (AudioShim.ages_ag_shim_fence_preroll(_reserve) < 0) return false;
            // Two callback periods and a margin: every playing voice has pre-rolled.
            uint timeout = (uint)(2000L * DspFrames / SampleRate) + 50;
            if (AudioShim.ages_ag_shim_fence_close(timeout) >= 0) return true;
            AudioShim.ages_ag_shim_fence_open(null);
            return false;
        }

        void IHotSwapFence.Unfence(string system, void* ctx, void* api, bool swapped)
        {
            AudioShim.ages_ag_shim_bind(api, ctx);
            uint gap = 0;
            AudioShim.ages_ag_shim_fence_open(&gap);
            LastSwapUnderrunMs = gap * 1000f / Mathf.Max(1, SampleRate);
            if (gap > 0) Debug.LogWarning($"[ages] audio underran for {LastSwapUnderrunMs:f1} ms during the swap");
        }

        void IHotSwapParticipant.OnSwapped(in AgesSwapReport report) => Swapped?.Invoke(report);

        /// <summary>
        /// The library's state blob (for a save game). state_save needs the whole
        /// context fenced, which this does; SystemHandle.SaveState alone would not.
        /// </summary>
        public byte[] SaveState()
        {
            Attach();
            if (!((IHotSwapFence)this).Fence(AudioGraphSystem.Name))
                throw new InvalidOperationException("the audio fence did not close");
            try { return AudioGraphSystem.Handle.SaveState(); }
            finally
            {
                var handle = AudioGraphSystem.Handle;
                ((IHotSwapFence)this).Unfence(AudioGraphSystem.Name, handle.Context, handle.Desc->api, false);
            }
        }
    }
}
