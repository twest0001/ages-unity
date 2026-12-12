// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Ages.Audiograph.EditorTools;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.Audiograph.Spike
{
    /// <summary>
    /// Spike S0: what 64 sources cost as IAudioGenerator voices and as
    /// OnAudioFilterRead voices, with the mixer pumped by AudioRenderer.
    ///   -executeMethod Ages.Audiograph.Spike.SpikeS0.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class SpikeS0
    {
        const string Key = "Ages.Audiograph.SpikeS0";
        const int Sources = 64, Warmup = 50, Measured = 300, Fps = 50;

        enum Mode { Nothing, ClipOnly, FilterRead, Generator }

        static readonly List<GameObject> s_Objects = new List<GameObject>();
        static readonly List<AgesVoice> s_Voices = new List<AgesVoice>();
        static AgesAudioGraph s_Graph;
        static AudioClip s_One;
        static int s_Mode, s_Frame;
        static long s_Ticks, s_Samples;
        static ulong s_ShimNs;
        static float s_Peak;
        static bool s_Recording;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(Key, false)) return;
            EditorApplication.update -= Tick;
            EditorApplication.update += Tick;
        }

        static void Tick()
        {
            if (!EditorApplication.isPlaying) return;
            try { Step(); }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL spike S0 | " + e);
                Finish(1);
            }
        }

        static void Step()
        {
            if (!s_Recording)
            {
                var config = AudioSettings.GetConfiguration();
                config.numRealVoices = 128; // otherwise sources beyond 32 are virtualised and cost nothing
                config.numVirtualVoices = 512;
                config.sampleRate = 48000;
                AudioSettings.Reset(config);
                Time.captureFramerate = Fps;
                if (!AudioRenderer.Start()) throw new InvalidOperationException("AudioRenderer did not start");
                s_Recording = true;
                s_Mode = 0;
                s_Frame = 0;
                return;
            }

            if (s_Frame == 0) Setup((Mode)s_Mode);
            int frames = AudioRenderer.GetSampleCountForCaptureFrame();
            using (var buffer = new NativeArray<float>(frames * ChannelCount(), Allocator.TempJob))
            {
                if (s_Frame == Warmup)
                {
                    s_Ticks = 0;
                    s_Samples = 0;
                    s_Peak = 0;
                    s_ShimNs = AudioShim.Stats().render_ns_total;
                }
                var clock = Stopwatch.StartNew();
                AudioRenderer.Render(buffer);
                clock.Stop();
                if (s_Frame >= Warmup)
                {
                    s_Ticks += clock.Elapsed.Ticks;
                    s_Samples += frames;
                    for (int i = 0; i < buffer.Length; i++) s_Peak = Math.Max(s_Peak, Math.Abs(buffer[i]));
                }
            }
            if (++s_Frame < Warmup + Measured) return;

            double seconds = s_Samples / 48000.0;
            double mix = new TimeSpan(s_Ticks).TotalMilliseconds / seconds;
            double dsp = (AudioShim.Stats().render_ns_total - s_ShimNs) / 1e6 / seconds;
            Debug.Log($"AGES-INFO spike S0 | {(Mode)s_Mode}: {Sources} sources, mixer {mix:0.00} ms per second of audio, " +
                      $"of which graph DSP {dsp:0.00} ms; output peak {s_Peak:0.000}");
            Teardown();
            s_Frame = 0;
            if (++s_Mode <= (int)Mode.Generator) return;
            Debug.Log($"AGES-PASS spike S0 measured | {AudioSettings.outputSampleRate} Hz, " +
                      $"dsp buffer {AudioSettings.GetConfiguration().dspBufferSize}, " +
                      $"real voices {AudioSettings.GetConfiguration().numRealVoices}");
            Finish(0);
        }

        static int ChannelCount() => AgesAudioGraphWorld.ChannelCount(AudioSettings.speakerMode);

        static void Setup(Mode mode)
        {
            if (mode == Mode.Nothing) return;
            var listener = new GameObject("listener", typeof(AudioListener));
            s_Objects.Add(listener);
            if (s_One == null)
            {
                var ones = new float[48000];
                for (int i = 0; i < ones.Length; i++) ones[i] = 1f;
                s_One = AudioClip.Create("one", ones.Length, 1, 48000, false);
                s_One.SetData(ones, 0);
            }
            if (s_Graph == null) s_Graph = Graph();

            for (int i = 0; i < Sources; i++)
            {
                var go = new GameObject("source " + i);
                go.SetActive(false);
                s_Objects.Add(go);
                var source = go.AddComponent<AudioSource>();
                source.playOnAwake = false;
                source.volume = 1f / Sources;
                if (mode == Mode.Generator)
                {
                    var graph = go.AddComponent<AgesAudioGraphSource>();
                    graph.graph = s_Graph;
                    go.SetActive(true);
                    continue;
                }
                source.clip = s_One;
                source.loop = true;
                if (mode == Mode.FilterRead)
                {
                    var voice = AgesAudioGraphWorld.Instance.CreateVoice(s_Graph, VoiceSettings.Default);
                    s_Voices.Add(voice);
                    go.AddComponent<OnAudioFilterReadVoice>().voice = voice.ShimId;
                }
                go.SetActive(true);
                source.Play();
            }
        }

        static AgesAudioGraph Graph()
        {
            var doc = new GraphDocument();
            var sine = new DocNode { id = "sine", op = "ages.osc.sine.audio" };
            sine.pins.Add(new DocPin { name = "Frequency", value = "440" });
            doc.nodes.Add(sine);
            doc.outputs.Add(new DocOutput { name = "Mono", type = "Audio", role = "Channel0", from = "sine.Audio" });
            var compiled = GraphCompiler.Compile(doc, OpCatalog.Current);
            if (!compiled.Ok) throw new InvalidOperationException(string.Join("; ", compiled.diagnostics));
            var asset = ScriptableObject.CreateInstance<AgesAudioGraph>();
            asset.hideFlags = HideFlags.HideAndDontSave;
            compiled.Apply(asset, AgesAudioGraph.StableId("spike:s0"));
            return asset;
        }

        static void Teardown()
        {
            foreach (var go in s_Objects) UnityEngine.Object.DestroyImmediate(go);
            s_Objects.Clear();
            foreach (var voice in s_Voices) voice.Dispose();
            s_Voices.Clear();
        }

        static void Finish(int code)
        {
            Teardown();
            if (s_Recording) AudioRenderer.Stop();
            s_Recording = false;
            SessionState.SetBool(Key, false);
            EditorApplication.update -= Tick;
            if (Application.isBatchMode) EditorApplication.Exit(code);
        }
    }
}
