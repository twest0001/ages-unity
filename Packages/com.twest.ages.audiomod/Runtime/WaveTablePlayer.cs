// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Threading;
using UnityEngine;

namespace Ages.AudioMod
{
    public enum WaveTableInterpolation { None, Linear, Cubic }

    /// <summary>
    /// Plays a wave table through this AudioSource. The audio callback does not
    /// allocate, and is fenced while the library is swapped.
    /// </summary>
    [RequireComponent(typeof(AudioSource))]
    [AddComponentMenu("AGES/Audio Modulation/Wave Table Player")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed unsafe class WaveTablePlayer : MonoBehaviour, IHotSwapParticipant, IHotSwapFence
    {
        const int MaxFrames = 8192;

        [Tooltip("Wave table that is played.")]
        public WaveTableAsset table;
        [Tooltip("Pitch of the played note in Hz.")]
        public float frequency = 220f;
        [Range(0f, 1f)] public float amplitude = 0.5f;
        [Tooltip("How samples between table entries are blended: none, linear, or cubic.")]
        public WaveTableInterpolation interpolation = WaveTableInterpolation.Linear;
        [Tooltip("Play once and stop instead of looping.")]
        public bool oneShot;

        readonly float[] _mono = new float[MaxFrames];
        AgesAmTableState _state;

        // Read by the audio thread.
        IntPtr _api, _context;
        uint _id;
        int _sampleRate, _fenced = 1, _inFlight;

        public string SystemName => AudioModSystem.Name;
        public bool Finished => (_state.flags & 1u) != 0;

        void OnEnable()
        {
            if (table == null) { Debug.LogWarning("Wave Table Player has no table.", this); return; }
            var system = AudioModSystem.Open();
            _id = table.Id;
            _sampleRate = AudioSettings.outputSampleRate;
            Register(system.Context, ref system.Api);
            system.Closed += OnClosed;
            HotSwap.Add(this);
            fixed (AgesAmApi* api = &system.Api) _api = (IntPtr)api;
            _context = (IntPtr)system.Context;
            _state = default;
            Volatile.Write(ref _fenced, 0);
        }

        void OnDisable()
        {
            if (_id == 0) return;
            Close();
            AudioModSystem.Handle.Closed -= OnClosed;
            HotSwap.Remove(this);
            _id = 0; // the table stays registered for other players until the library closes
        }

        /// <summary>Start a one-shot again.</summary>
        public void Retrigger()
        {
            if (_id == 0 || !Close()) return;
            _state = default;
            Volatile.Write(ref _fenced, 0);
        }

        bool Register(void* ctx, ref AgesAmApi api)
        {
            var samples = table.Sample();
            fixed (float* pointer = samples)
                return api.table_register(ctx, _id, pointer, (uint)samples.Length) >= 0;
        }

        void OnClosed() => Close();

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

        void OnAudioFilterRead(float[] data, int channels)
        {
            Interlocked.Increment(ref _inFlight);
            try
            {
                if (Volatile.Read(ref _fenced) != 0 || channels < 1) return;
                int frames = data.Length / channels;
                if (frames > MaxFrames) return;
                fixed (float* mono = _mono)
                fixed (AgesAmTableState* state = &_state)
                {
                    var render = new AgesAmTableRender
                    {
                        size = (uint)sizeof(AgesAmTableRender), version = 1, table_id = _id,
                        interpolation = (int)interpolation, flags = oneShot ? 1u : 0u, frames = (uint)frames,
                        frequency = frequency, sample_rate = _sampleRate, amplitude = amplitude,
                        @out = mono, state = state,
                    };
                    if (((AgesAmApi*)_api)->table_render((void*)_context, &render) < 0) return;
                }
                for (int f = 0; f < frames; f++)
                    for (int c = 0; c < channels; c++)
                        data[f * channels + c] = _mono[f];
            }
            finally
            {
                Interlocked.Decrement(ref _inFlight);
            }
        }

        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api)
            => _id == 0 || Register(ctx, ref *(AgesAmApi*)api);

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
            if (system != SystemName || _id == 0) return;
            _context = (IntPtr)ctx;
            Volatile.Write(ref _fenced, 0);
        }
    }
}
