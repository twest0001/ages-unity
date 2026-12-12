// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HotSwap.Request and HotSwap.History exist only where HotSwap.cs defines
// AGES_HOTSWAP (the editor); players build without the swap button.
#if UNITY_EDITOR
#define AGES_HOTSWAP
#endif
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Audiograph.Sample
{
    /// <summary>
    /// The audio graph sample: a synth pad with note buttons and a cutoff slider,
    /// twenty one-shot footsteps moving around the listener, sixty-four drones on
    /// one mixer bus, and a hot swap button. Every sound is generated.
    /// </summary>
    [DefaultExecutionOrder(-300)]
    public sealed class AudioGraphSampleController : MonoBehaviour
    {
        public AgesAudioGraphSource pad;
        public AgesAudioGraph footstep, drone;
        public AgesAudioBuffer click;
        public AgesAudioGraphBus bus;
        public int footsteps = 20, drones = 64;

        static readonly (string name, float hz)[] Notes =
            { ("C", 130.81f), ("D", 146.83f), ("E", 164.81f), ("G", 196f), ("A", 220f), ("C'", 261.63f) };

        readonly List<AgesAudioGraphSource> _walkers = new List<AgesAudioGraphSource>();
        readonly List<float> _nextStep = new List<float>();
        readonly List<AgesAudioGraphSource> _drones = new List<AgesAudioGraphSource>();
        float _cutoff = 1200f;
        bool _walking = true, _droning = true;

        void Awake() => click.SetSamples(Click(48000), 1, 48000);

        // A short burst of falling noise: a heel on gravel, near enough.
        static float[] Click(int rate)
        {
            var samples = new float[rate / 8];
            uint seed = 12345;
            float low = 0;
            for (int i = 0; i < samples.Length; i++)
            {
                seed = seed * 1103515245u + 12345u;
                float noise = ((seed >> 16) & 0x7FFF) / 16384f - 1f;
                float fall = 1f - (float)i / samples.Length;
                low += (noise - low) * 0.25f;
                samples[i] = low * fall * fall * fall;
            }
            return samples;
        }

        void Start()
        {
            for (int i = 0; i < footsteps; i++)
            {
                var source = Spawn("Footstep " + i, footstep, null);
                var audio = source.GetComponent<AudioSource>();
                audio.spatialBlend = 1f;
                audio.rolloffMode = AudioRolloffMode.Linear;
                audio.maxDistance = 30f;
                audio.volume = 0.6f;
                source.gameObject.SetActive(true);
                _walkers.Add(source);
                _nextStep.Add(Time.time + 0.5f + i * 0.037f);
            }
            for (int i = 0; i < drones; i++)
            {
                var source = Spawn("Drone " + i, drone, bus);
                source.playOnEnable = true;
                source.inputs.Add(new InputOverride
                    { name = "Pitch", floatValue = 55f * Mathf.Pow(2f, (i % 12 * 7 % 12) / 12f) * (1 + i / 32) });
                source.gameObject.SetActive(true);
                _drones.Add(source);
            }
        }

        AgesAudioGraphSource Spawn(string label, AgesAudioGraph graph, AgesAudioGraphBus to)
        {
            var go = new GameObject(label);
            go.SetActive(false);
            go.transform.SetParent(transform, false);
            go.AddComponent<AudioSource>().playOnAwake = false;
            var source = go.AddComponent<AgesAudioGraphSource>();
            source.graph = graph;
            source.bus = to;
            source.playOnEnable = false;
            return source;
        }

        void Update()
        {
            for (int i = 0; i < _walkers.Count; i++)
            {
                float angle = Time.time * (0.2f + i * 0.01f) + i * 0.9f, radius = 3f + i % 5 * 2f;
                _walkers[i].transform.position = new Vector3(Mathf.Cos(angle) * radius, 0, Mathf.Sin(angle) * radius);
                if (!_walking || Time.time < _nextStep[i]) continue;
                _nextStep[i] = Time.time + 0.45f + i % 4 * 0.05f;
                var voice = _walkers[i].Voice;
                if (voice == null) _walkers[i].Play();
                else voice.Restart();
            }
        }

        void OnGUI()
        {
            GUILayout.BeginArea(new Rect(16, 16, 520, Screen.height - 32));
            GUILayout.Label("Synth pad");
            GUILayout.BeginHorizontal();
            foreach (var note in Notes)
                if (GUILayout.Button(note.name, GUILayout.Width(56)))
                {
                    pad.SetFloat("Note", note.hz);
                    pad.Trigger("Press");
                }
            if (GUILayout.Button("Release")) pad.Trigger("Release");
            GUILayout.EndHorizontal();
            GUILayout.Label($"Cutoff {_cutoff:0} Hz");
            float cutoff = GUILayout.HorizontalSlider(_cutoff, 100f, 8000f);
            if (!Mathf.Approximately(cutoff, _cutoff)) pad.SetFloat("Cutoff", _cutoff = cutoff);

            GUILayout.Space(12);
            _walking = GUILayout.Toggle(_walking, $"{_walkers.Count} footsteps (3D, one source each)");
            bool droning = GUILayout.Toggle(_droning, $"{_drones.Count} drones on one mixer bus");
            if (droning != _droning)
            {
                _droning = droning;
                foreach (var source in _drones)
                    if (droning) source.Play();
                    else source.Stop();
            }

            GUILayout.Space(12);
#if AGES_HOTSWAP
            if (GUILayout.Button("Hot swap the audio library")) HotSwap.Request(AudioGraphSystem.Name);
#endif
            var world = AgesAudioGraphWorld.Existing;
            if (world != null)
            {
                var stats = AudioShim.Stats();
                GUILayout.Label($"Voices {stats.voices}   underruns {stats.underruns}   " +
                                $"render {stats.render_ns_last / 1000} µs (max {stats.render_ns_max / 1000} µs)");
                GUILayout.Label($"Last swap gap {world.LastSwapUnderrunMs:0.0} ms");
#if AGES_HOTSWAP
                var history = HotSwap.History;
                if (history.Count > 0)
                {
                    var last = history[history.Count - 1];
                    GUILayout.Label($"Last swap: {last.System} build {last.BuildId} in {last.HostMilliseconds:0.0} ms");
                }
#endif
            }
            GUILayout.EndArea();
        }
    }
}
