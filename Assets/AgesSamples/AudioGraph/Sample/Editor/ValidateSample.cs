// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using Ages.Audiograph.EditorTools;
using Ages.EditorKit;
using Unity.GraphToolkit.Editor;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Audiograph.Sample
{
    /// <summary>
    /// Plays the sample scene for 60 seconds of audio, mixed through AudioRenderer:
    /// every voice running, sound on the master without clipping, no underrun or
    /// render error.
    ///   -executeMethod Ages.Audiograph.Sample.ValidateSample.Run
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class ValidateSample
    {
        const string Key = "Ages.Audiograph.ValidateSample";
        const int Fps = 50, Frames = 60 * Fps;

        static int s_Frame;
        static bool s_Recording;
        static float s_Peak;
        static uint s_Voices;

        // Probes and edit-while-playing, checked inside the same minute.
        const string LiveFolder = "Assets/AgesSamples/AudioGraph/Sample/Content/Live";
        const string LiveGraph = LiveFolder + "/Edited.agesaudiograph";
        static AgesVoice s_Edited;
        static byte[] s_Before;
        static string s_Live;

        /// <summary>After the check, screenshot the windows with the voices still playing; that exits.</summary>
        internal const string ThenCaptureKey = Key + ".ThenCapture";

        public static void Run()
        {
            EditorSceneManager.OpenScene(BuildAudioGraphSample.Scene);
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
                Debug.LogError("AGES-FAIL audiograph sample plays | " + e);
                Finish(1);
            }
        }

        static void Step()
        {
            if (!s_Recording)
            {
                Time.captureFramerate = Fps;
                if (!AudioRenderer.Start()) throw new InvalidOperationException("AudioRenderer did not start");
                s_Recording = true;
                s_Frame = 0;
                s_Peak = 0;
                s_Voices = 0;
                AudioShim.ages_ag_shim_stats_reset();
                s_Live = null;
                LiveProbes.Force = true; // no graph window in batch mode
                return;
            }

            // Press a note early on so the pad is heard.
            if (s_Frame == Fps)
            {
                var pad = GameObject.Find("Synth Pad").GetComponent<AgesAudioGraphSource>();
                pad.SetFloat("Note", 220f);
                pad.Trigger("Press");
            }
            LiveChecks();
            int channels = AgesAudioGraphWorld.ChannelCount(AudioSettings.speakerMode);
            using (var buffer = new NativeArray<float>(AudioRenderer.GetSampleCountForCaptureFrame() * channels,
                       Allocator.TempJob))
            {
                AudioRenderer.Render(buffer);
                for (int i = 0; i < buffer.Length; i++) s_Peak = Math.Max(s_Peak, Math.Abs(buffer[i]));
            }
            s_Voices = Math.Max(s_Voices, AudioShim.Stats().voices);
            if (++s_Frame < Frames) return;

            var stats = AudioShim.Stats();
            var world = AgesAudioGraphWorld.Existing;
            bool ok = world != null && s_Voices >= 85 && stats.underruns == 0 && stats.render_errors == 0 &&
                      s_Peak > 0.02f && s_Peak < 0.99f && // heard, and not clipping
                      s_Live != null && s_Live.StartsWith("ok", StringComparison.Ordinal);
            string detail = $"60 s, {s_Voices} voices, {stats.underruns} underruns, {stats.render_errors} render errors, " +
                            $"peak {s_Peak:0.000}, slowest render call {stats.render_ns_max / 1000} us, " +
                            $"graph DSP {stats.render_ns_total / 1e9 / 60 * 100:0.0}% of real time, live: {s_Live}";
            Debug.Log((ok ? "AGES-PASS" : "AGES-FAIL") + " audiograph sample plays | " + detail);
            Finish(ok ? 0 : 1);
        }

        // Probe values must reach the graph's ports, and a saved edit must reach a playing voice.
        static void LiveChecks()
        {
            if (s_Frame == 30 * Fps)
            {
                s_Live = $"{LiveProbes.Shown.Count} probed ports, {LiveProbes.Shown.Values.Count(t => t.EndsWith(" dB"))} levels";
                if (LiveProbes.Shown.Values.All(t => !t.EndsWith(" dB"))) s_Live = "FAILED probes: " + s_Live;
            }
            else if (s_Frame == 40 * Fps)
            {
                if (!AssetDatabase.IsValidFolder(LiveFolder))
                    AssetDatabase.CreateFolder(Path.GetDirectoryName(LiveFolder), Path.GetFileName(LiveFolder));
                AssetDatabase.CopyAsset(Path.GetDirectoryName(LiveFolder) + "/Drone.agesaudiograph", LiveGraph);
                var graph = AssetDatabase.LoadAssetAtPath<AgesAudioGraph>(LiveGraph);
                s_Before = graph.Blob;
                s_Edited = AgesAudioGraphWorld.Instance.CreateVoice(graph, VoiceSettings.Default);
            }
            else if (s_Frame == 41 * Fps)
            {
                var authored = GraphDatabase.LoadGraph<AudioGraphAsset>(LiveGraph);
                var level = authored.GetNodes().OfType<OpNode>().First(n => n.OpName == "ages.math.mul.audio_float");
                authored.UndoBeginRecordGraph("Edit while playing");
                level.GetInputPortByName(OpNode.InputPrefix + "AdditionalOperands").TrySetValue(0.001f);
                authored.UndoEndRecordGraph();
                GraphDatabase.SaveGraph(authored);
                AssetDatabase.ImportAsset(LiveGraph, ImportAssetOptions.ForceUpdate);
            }
            else if (s_Frame == 43 * Fps)
            {
                var graph = s_Edited.Graph;
                bool ok = graph != null && !ReferenceEquals(graph.Blob, s_Before) &&
                          !graph.Blob.SequenceEqual(s_Before) && AgesAudioGraphWorld.Instance.IsCurrent(graph) &&
                          s_Edited.IsAlive && !s_Edited.IsFinished;
                s_Live = (ok && s_Live.StartsWith("FAILED", StringComparison.Ordinal) == false ? "ok, " : "FAILED, ") +
                         s_Live + (ok ? ", edit reached the playing voice" : ", edit did NOT reach the playing voice");
                s_Edited.Dispose();
                s_Edited = null;
            }
        }

        static void Finish(int code)
        {
            LiveProbes.Force = false;
            AssetDatabase.DeleteAsset(LiveFolder);
            if (s_Recording) AudioRenderer.Stop();
            s_Recording = false;
            SessionState.SetBool(Key, false);
            EditorApplication.update -= Tick;
            if (SessionState.GetBool(ThenCaptureKey, false))
            {
                SessionState.EraseBool(ThenCaptureKey);
                AgesWindowCapture.CaptureDocs(); // exits when the images are written
                return;
            }
            if (Application.isBatchMode) EditorApplication.Exit(code);
        }
    }
}
