// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Threading;
using UnityEngine;

namespace Ages.AudioMod
{
    public enum AnalyzerKind { Meter, Loudness, Lkfs, Spectrum, Pitch, Onset }

    /// <summary>
    /// Pushes the audio that passes through this AudioSource or AudioListener into
    /// an analyzer and reads the latest result each frame. The audio callback
    /// does not allocate, and is fenced while the library is swapped.
    /// </summary>
    [AddComponentMenu("AGES/Audio Modulation/Audio Analyzer Tap")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed unsafe class AudioAnalyzerTap : MonoBehaviour, IHotSwapParticipant, IHotSwapFence
    {
        [Tooltip("What to measure on the audio that passes through, such as level or spectrum.")]
        public AnalyzerKind kind = AnalyzerKind.Meter;
        [Tooltip("Meter: 0 mean squared, 1 RMS, 2 peak. Spectrum: 0 linear, 1 mel, 2 constant-Q.")]
        public int mode = 1;
        [Tooltip("0 = the kind's default")] public int fftSize;
        [Tooltip("Mel and constant-Q bands; 0 = default")] public int bands;
        [Tooltip("Smoothing time in milliseconds when the reading rises; higher is slower.")]
        public float attackMs = 300f;
        [Tooltip("Smoothing time in milliseconds when the reading falls; higher is slower.")]
        public float releaseMs = 300f;

        AgesAmAnalyzer _analyzer;
        float[] _values = new float[16];
        AgesAmAnalysisInfo _info;

        // Read by the audio thread.
        IntPtr _api, _context;
        int _channels, _fenced, _inFlight;

        public AgesAmAnalyzer Handle => _analyzer;
        public AgesAmAnalysisInfo Info => _info;
        /// <summary>Info.rows rows of Info.stride values; see ages_audiomod.h.</summary>
        public float[] Values => _values;
        public string SystemName => AudioModSystem.Name;

        void OnEnable()
        {
            var system = AudioModSystem.Open();
            _channels = ChannelCount(AudioSettings.speakerMode);
            var desc = new AgesAmAnalyzerDesc
            {
                size = (uint)sizeof(AgesAmAnalyzerDesc), version = 1, kind = (int)kind, mode = mode,
                channels = (uint)_channels, sample_rate = (uint)AudioSettings.outputSampleRate,
                fft_size = (uint)Mathf.Max(0, fftSize), bands = (uint)Mathf.Max(0, bands),
                attack_ms = attackMs, release_ms = releaseMs,
            };
            AgesAmAnalyzer analyzer;
            AgesCore.Check(system.Api.analyzer_create(system.Context, &desc, &analyzer), "analyzer_create");
            _analyzer = analyzer;
            system.Closed += OnClosed;
            HotSwap.Add(this);
            fixed (AgesAmApi* api = &system.Api) _api = (IntPtr)api;
            _context = (IntPtr)system.Context;
            Volatile.Write(ref _fenced, 0);
        }

        void OnDisable()
        {
            Close();
            var system = AudioModSystem.Handle;
            system.Closed -= OnClosed;
            HotSwap.Remove(this);
            if (_analyzer.id != 0 && system.IsAttached) system.Api.analyzer_destroy(system.Context, _analyzer);
            _analyzer = default;
        }

        void OnClosed()
        {
            Close();
            _analyzer = default;
        }

        // Stops the audio thread's calls. False if one did not return in time.
        bool Close()
        {
            Interlocked.Exchange(ref _fenced, 1);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            while (Volatile.Read(ref _inFlight) != 0)
            {
                if (clock.ElapsedMilliseconds > 500) return false;
                Thread.Yield();
            }
            return true;
        }

        void Update()
        {
            var system = AudioModSystem.Handle;
            if (_analyzer.id == 0 || !system.IsAttached) return;
            AgesAmAnalysisInfo info;
            fixed (float* values = _values)
                system.Api.analyzer_read(system.Context, _analyzer, &info, values, (uint)_values.Length);
            long needed = (long)info.rows * info.stride;
            if (needed > _values.Length) { _values = new float[needed]; return; } // read again next frame
            _info = info;
        }

        void OnAudioFilterRead(float[] data, int channels)
        {
            Interlocked.Increment(ref _inFlight);
            try
            {
                if (Volatile.Read(ref _fenced) != 0 || channels != _channels) return;
                fixed (float* samples = data)
                    ((AgesAmApi*)_api)->analyzer_push((void*)_context, _analyzer, samples, (uint)(data.Length / channels));
            }
            finally
            {
                Interlocked.Decrement(ref _inFlight);
            }
        }

        static int ChannelCount(AudioSpeakerMode speakers)
        {
            switch (speakers)
            {
                case AudioSpeakerMode.Mono: return 1;
                case AudioSpeakerMode.Quad: return 4;
                case AudioSpeakerMode.Surround: return 5;
                case AudioSpeakerMode.Mode5point1: return 6;
                case AudioSpeakerMode.Mode7point1: return 8;
                default: return 2;
            }
        }

        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api) => true;
        void IHotSwapParticipant.OnSwapped(in AgesSwapReport report) { }

        bool IHotSwapFence.Fence(string system)
        {
            if (system != SystemName) return true;
            if (Close()) return true;
            Volatile.Write(ref _fenced, 0);
            return false;
        }

        void IHotSwapFence.Unfence(string system, void* ctx, void* api, bool swapped)
        {
            if (system != SystemName) return;
            // The table is copied into the same slot; only the context moves.
            _context = (IntPtr)ctx;
            Volatile.Write(ref _fenced, 0);
        }
    }
}
