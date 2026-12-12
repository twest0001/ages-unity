// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// A whole clip analysed ahead of time. Set the clip and kind, then choose
    /// Analyze in the asset's context menu; the results are stored in the asset.
    /// The clip must load as Decompress On Load.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Audio Analysis", fileName = "Analysis")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class AudioAnalysisAsset : ScriptableObject
    {
        [Tooltip("Audio clip to analyze; it must load as Decompress On Load.")]
        public AudioClip clip;
        [Tooltip("What to measure, such as level, spectrum, or onsets.")]
        public AnalyzerKind kind = AnalyzerKind.Onset;
        [Tooltip("Meter: 0 mean squared, 1 RMS, 2 peak. Spectrum: 0 linear, 1 mel, 2 constant-Q.")]
        public int mode = 1;
        [Tooltip("0 = the kind's default")] public int fftSize;
        [Tooltip("Mel and constant-Q bands; 0 = default")] public int bands;

        [SerializeField, HideInInspector] float[] _values = Array.Empty<float>();
        [Tooltip("Stored size of the analysis result; filled in by Analyze.")]
        [SerializeField] int _entries, _rows, _stride;
        [Tooltip("Stored timing of the analysis result in seconds; filled in by Analyze.")]
        [SerializeField] double _entrySeconds, _firstTime;

        public int Entries => _entries;
        public int Rows => _rows;
        public int Stride => _stride;

        /// <summary>Entry i is at FirstTime + i * EntrySeconds.</summary>
        public double EntrySeconds => _entrySeconds;
        public double FirstTime => _firstTime;

        /// <summary>One number of one entry; the layout of a row is in ages_audiomod.h.</summary>
        public float Value(int entry, int row, int field) => _values[(entry * _rows + row) * _stride + field];

        /// <summary>The last entry at or before `time` seconds, or -1.</summary>
        public int EntryAt(double time)
        {
            if (_entries == 0 || _entrySeconds <= 0.0 || time < _firstTime) return -1;
            return (int)Math.Min(_entries - 1, Math.Floor((time - _firstTime) / _entrySeconds));
        }

        [ContextMenu("Analyze")]
        public unsafe void Analyze()
        {
            if (clip == null) { Debug.LogWarning("Audio Analysis has no clip.", this); return; }
            var samples = new float[clip.samples * clip.channels];
            if (!clip.GetData(samples, 0))
            {
                Debug.LogWarning("Could not read the clip; set its load type to Decompress On Load.", this);
                return;
            }

            var system = AudioModSystem.Open();
            var desc = new AgesAmAnalyzerDesc
            {
                size = (uint)sizeof(AgesAmAnalyzerDesc), version = 1, kind = (int)kind, mode = mode,
                channels = (uint)clip.channels, sample_rate = (uint)clip.frequency,
                fft_size = (uint)Mathf.Max(0, fftSize), bands = (uint)Mathf.Max(0, bands),
                attack_ms = 300f, release_ms = 300f,
            };
            AgesAmOfflineInfo info = default;
            float[] values;
            fixed (float* input = samples)
            {
                // The first call only asks for the size; it fills `info` when the description is good.
                int sized = system.Api.analyze_offline(system.Context, &desc, input, (ulong)clip.samples, null, 0, &info);
                if (info.size == 0) AgesCore.Check(sized, "analyze_offline");
                values = new float[checked((int)info.values_needed)];
                if (values.Length > 0)
                    fixed (float* output = values)
                        AgesCore.Check(system.Api.analyze_offline(system.Context, &desc, input, (ulong)clip.samples,
                            output, (ulong)values.Length, &info), "analyze_offline");
            }

            _values = values;
            _entries = (int)info.entries;
            _rows = (int)info.rows;
            _stride = (int)info.stride;
            _entrySeconds = info.entry_seconds;
            _firstTime = info.first_time;
#if UNITY_EDITOR
            UnityEditor.EditorUtility.SetDirty(this);
#endif
        }
    }
}
