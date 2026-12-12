// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// Records what its sources report into a replay file or an in-memory ring. Sources
    /// are the IReplaySource components on this GameObject (add more with AddSource).
    /// </summary>
    [AddComponentMenu("AGES/Replay/Replay Recorder")]
    [DefaultExecutionOrder(1000)] // self-clocked ticks run after game scripts have moved things
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayRecorder.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayRecorder : MonoBehaviour
    {
        [Tooltip("How to record. Empty: the defaults (a file, keyframes every 10 s, 30 Hz).")]
        public ReplayRecorderSettings settings;

        [Tooltip("File to write. {name} = this object, {date} = the time recording started. Relative paths are under Application.persistentDataPath.")]
        public string outputPath = "Replays/{name}_{date}.agrp";

        [Tooltip("Start recording when this component is enabled.")]
        public bool autoStart;

        readonly List<IReplaySource> _extra = new List<IReplaySource>();
        readonly List<IReplaySource> _active = new List<IReplaySource>();
        readonly List<(ulong key, uint nameId, byte[] data, uint flags)> _events = new List<(ulong, uint, byte[], uint)>();

        NativeRecorder _native;
        ReplayFrameWriter _writer;
        ReplayFileWriter _file;
        IReplayClockSource _clock;
        ReplayRecorderSettings _defaults;
        double _clockStart, _selfTime, _accumulator;
        uint _tick;
        string _pendingSegment;

        public bool IsRecording => _native != null;
        public NativeRecorder Native => _native;
        /// <summary>Time of the last recorded frame, seconds from the start of the recording.</summary>
        public double Time { get; private set; }
        public uint FramesRecorded { get; private set; }
        public uint FramesRefused { get; private set; }
        /// <summary>The file being (or last) written; null for a memory ring.</summary>
        public string FilePath { get; private set; }
        public ReplayFileWriter FileWriter => _file;

        public event Action<ReplayRecorder> RecordingStarted;
        public event Action<ReplayRecorder> RecordingStopped;

        public ReplayRecorderSettings EffectiveSettings
        {
            get
            {
                if (settings != null) return settings;
                if (_defaults == null) _defaults = ScriptableObject.CreateInstance<ReplayRecorderSettings>();
                return _defaults;
            }
        }

        /// <summary>Adds a source that is not a component on this GameObject (before recording starts).</summary>
        public void AddSource(IReplaySource source)
        {
            if (source != null && !_extra.Contains(source)) _extra.Add(source);
        }

        public void RemoveSource(IReplaySource source) => _extra.Remove(source);

        void Start()
        {
            if (autoStart && !IsRecording) StartRecording();
        }

        void OnDisable()
        {
            if (IsRecording) StopRecording();
        }

        void OnDestroy()
        {
            if (_defaults != null) Destroy(_defaults);
        }

        public static string ExpandPath(string pattern, string name)
        {
            string path = (pattern ?? "").Replace("{name}", name).Replace("{date}", DateTime.Now.ToString("yyyy-MM-dd_HH-mm-ss"));
            return Path.IsPathRooted(path) ? path : Path.Combine(Application.persistentDataPath, path);
        }

        /// <summary>Opens the library, creates a recorder and starts taking ticks.</summary>
        public void StartRecording(string path = null)
        {
            if (IsRecording) throw new InvalidOperationException("already recording");
            var s = EffectiveSettings;
            string file = s.storage == ReplayStorage.File ? ExpandPath(path ?? outputPath, name) : null;
            var native = new NativeRecorder(s.ToOptions(file != null ? Path.GetFileNameWithoutExtension(file) : name));
            try
            {
                _file = file != null ? new ReplayFileWriter(file) : null;
                FilePath = file;
                _native = native;
                var classes = new ReplayClassRegistry(native);
                _writer = new ReplayFrameWriter(native, classes);

                _active.Clear();
                foreach (var c in GetComponents<MonoBehaviour>())
                    if (c is IReplaySource source && c.enabled) _active.Add(source);
                foreach (var source in _extra)
                    if (!_active.Contains(source)) _active.Add(source);

                _tick = 0;
                _selfTime = _accumulator = 0;
                _clockStart = double.NaN;
                Time = 0;
                FramesRecorded = FramesRefused = 0;
                _events.Clear();
                _pendingSegment = null;

                foreach (var source in _active) source.BeginRecording(classes);
                _clock = null;
                foreach (var source in _active)
                    if (source is IReplayClockSource clock && clock.DrivesTicks)
                    {
                        _clock = clock;
                        break;
                    }
                _clock?.StartClock(OnClockTick);
                if (_active.Count == 0)
                    Debug.LogWarning("[ages:replay] the recorder has no source; add a Replay Recordable Source or a netcode source", this);
            }
            catch
            {
                Cleanup();
                throw;
            }
            RecordingStarted?.Invoke(this);
        }

        /// <summary>Finishes the file (index, summary) and releases the recorder.</summary>
        public void StopRecording()
        {
            if (!IsRecording) return;
            _clock?.StopClock();
            try
            {
                foreach (var source in _active) source.EndRecording();
                if (_events.Count > 0 && FramesRecorded > 0) RecordFrame(Time, _tick, capture: false);
                _native.FinalizeRecording();
                if (_file != null) _native.DrainOps(_file);
                _file?.Dispose();
            }
            catch (Exception e)
            {
                Debug.LogException(e, this);
            }
            Cleanup();
            RecordingStopped?.Invoke(this);
        }

        void Cleanup()
        {
            _clock = null;
            _active.Clear();
            try { _file?.Dispose(); }
            catch (IOException e) { Debug.LogError(e.Message, this); }
            _file = null;
            _writer?.Dispose();
            _writer = null;
            _native?.Dispose();
            _native = null;
        }

        void LateUpdate()
        {
            if (!IsRecording || _clock != null) return;
            var s = EffectiveSettings;
            float interval = 1f / Mathf.Max(1, s.tickRate);
            bool first = FramesRecorded == 0;
            if (!first)
            {
                _selfTime += UnityEngine.Time.deltaTime;
                _accumulator += UnityEngine.Time.deltaTime;
            }
            if (!first && _accumulator < interval - 1e-5) return;
            _accumulator = Math.Min(_accumulator - interval, interval); // one capture per frame at most
            if (_accumulator < 0) _accumulator = 0;
            Tick(_selfTime, _tick++);
        }

        void OnClockTick(double time, uint tick)
        {
            if (!IsRecording) return;
            if (double.IsNaN(_clockStart)) _clockStart = time;
            _tick = tick;
            Tick(Math.Max(Time, time - _clockStart), tick);
        }

        void Tick(double time, uint tick)
        {
            int every = Mathf.Max(1, EffectiveSettings.recordEveryNTicks);
            if (every > 1 && tick % (uint)every != 0 && FramesRecorded > 0) return;
            try { RecordFrame(time, tick, capture: true); }
            catch (Exception e)
            {
                Debug.LogException(e, this);
                Debug.LogError("[ages:replay] recording stopped after the error above", this);
                StopRecording();
            }
        }

        unsafe void RecordFrame(double time, uint tick, bool capture)
        {
            _native.BeginFrame(time, tick);
            Time = time;
            _writer.Time = time;
            _writer.Tick = tick;
            if (_pendingSegment != null)
            {
                _native.BeginSegment(_pendingSegment);
                _pendingSegment = null;
            }
            try
            {
                if (capture)
                    foreach (var source in _active) source.Capture(_writer);
                _writer.Flush();
                foreach (var e in _events)
                {
                    if (e.key != 0 && !_writer.TryGetSlot(e.key, out _))
                    {
                        Debug.LogWarning($"[ages:replay] event for key {e.key} dropped: no such object is being recorded", this);
                        continue;
                    }
                    fixed (byte* data = e.data)
                    {
                        var ev = new AgesReplayEvent { key = e.key, data = data, name_id = e.nameId, size = (uint)e.data.Length, flags = e.flags };
                        _native.AddEvents(&ev, 1);
                    }
                }
                _events.Clear();
            }
            finally
            {
                // The frame must be closed even if a source threw, or the recorder stays inside it.
                if (_native.EndFrame()) FramesRecorded++;
                else FramesRefused++;
            }
            if (_file != null)
            {
                _native.DrainOps(_file);
                if (_file.Error != null) throw new IOException($"writing {_file.Path} failed: {_file.Error.Message}", _file.Error);
            }
        }

        /// <summary>A game event, stored in the next frame. Key 0 is a global event.</summary>
        public void AddEvent(ulong key, string eventName, ReadOnlySpan<byte> data = default, bool keepOnSeek = false)
        {
            if (!IsRecording) return;
            if (data.Length > AgesReplayFormatH.AGES_REPLAY_MAX_EVENT_BYTES)
                throw new ArgumentException($"an event payload is at most {AgesReplayFormatH.AGES_REPLAY_MAX_EVENT_BYTES} bytes");
            _events.Add((key, ReplayEventNames.Register(eventName), data.ToArray(),
                         keepOnSeek ? AgesReplayH.AGES_REPLAY_EVENTF_KEEP_ON_SEEK : 0u));
        }

        /// <summary>Adds or replaces a timeline marker. A negative start means now.</summary>
        public void SetMarker(string markerName, string group = null, string meta = null, ReadOnlySpan<byte> data = default,
                              double start = -1, double end = -1)
        {
            if (!IsRecording) return;
            _native.SetMarker(markerName, group, meta, data, start, end);
            if (_file != null) _native.DrainOps(_file);
        }

        /// <summary>The next frame is also a keyframe.</summary>
        public void RequestKeyframe(bool full = true)
        {
            if (IsRecording) _native.RequestKeyframe(full);
        }

        /// <summary>The next frame starts a new segment (a scene or round change).</summary>
        public void BeginSegment(string segmentName) => _pendingSegment = segmentName;

        /// <summary>The last <paramref name="seconds"/> as a standalone finalized replay (needs ring seconds).</summary>
        public byte[] Snapshot(double seconds, bool trim = true)
        {
            if (!IsRecording) throw new InvalidOperationException("not recording");
            double from = Math.Max(0, Time - seconds);
            var bytes = _native.Snapshot(from, double.MaxValue);
            // The library's copy starts at the keyframe before `from`; trimming re-records from `from`.
            return trim ? ReplayClip.Extract(bytes, from, double.MaxValue) : bytes;
        }

        public string SaveClip(double seconds, string path)
        {
            string full = ExpandPath(path, name);
            Directory.CreateDirectory(Path.GetDirectoryName(full));
            File.WriteAllBytes(full, Snapshot(seconds));
            return full;
        }
    }

    /// <summary>Event names by id, so a player in the same process can report names, not just ids.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ReplayEventNames
    {
        static readonly Dictionary<uint, string> s_Names = new Dictionary<uint, string>();

        public static uint Register(string name)
        {
            uint id = AgesCore.NameId(name);
            s_Names[id] = name;
            return id;
        }

        public static string Find(uint id) => s_Names.TryGetValue(id, out var n) ? n : null;
    }
}
