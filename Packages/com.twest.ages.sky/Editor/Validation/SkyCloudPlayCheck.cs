// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Debug = UnityEngine.Debug;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// The clouds as a game shows them: Play mode, a camera looking up at the sky, one rendered frame
    /// per player-loop frame, once still and once moving, with and without the noise filter.
    /// Measures the speckle (spatial noise: how far a pixel is from the mean of its 3x3 neighbourhood),
    /// the flicker of a still camera (standard deviation over eight frames), whether the cloud
    /// reconstruction kept its history, and what the filter costs at 1080p.
    /// -executeMethod Ages.Sky.Editor.SkyCloudPlayCheck.Run (ends the editor when done).
    /// AGES_SKY_PLAY_DIR: where the PNGs go. AGES_SKY_PLAY_FILTER: the filter strength to compare
    /// against the unfiltered image (default: the component's own).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class SkyCloudPlayCheck
    {
        const int Width = 1280, Height = 720, Fps = 30, Settle = 45, Captured = 8;
        const string PendingKey = "Ages.Sky.PlayCheck.Pending";

        struct Phase
        {
            public string name;
            public bool moving;
            public float filter;
            public SkyCloudQuality level;
        }

        sealed class Result
        {
            public Phase phase;
            public float spatial, flicker;
            public uint history;
        }

        static List<Phase> s_Phases;
        static readonly List<Result> s_Results = new List<Result>();
        static SkyRenderRig s_Rig;
        static SkyDemoScene s_Demo;
        static AgesVolumetricClouds s_Clouds;
        static RenderTexture s_Target, s_Big;
        static Texture2D s_Image;
        static readonly List<Color[]> s_Frames = new List<Color[]>();
        static string s_Dir;
        static int s_Phase, s_Frame, s_LastPlayerFrame;
        static bool s_Exiting, s_Failed;
        static string s_Cost = "";
        static float s_Filter;

        public static void Run()
        {
            s_Dir = Environment.GetEnvironmentVariable("AGES_SKY_PLAY_DIR");
            if (string.IsNullOrEmpty(s_Dir)) s_Dir = Path.Combine(SystemPaths.ProjectRoot, "native", "out", "validation", "cloud-play");
            Directory.CreateDirectory(s_Dir);
            float.TryParse(Environment.GetEnvironmentVariable("AGES_SKY_PLAY_FILTER") ?? "", System.Globalization.NumberStyles.Float,
                           System.Globalization.CultureInfo.InvariantCulture, out s_Filter);
            if (s_Filter <= 0f) s_Filter = SkyCloudQualityMap.DefaultFilter;
            s_Phases = new List<Phase>
            {
                new Phase { name = "still_before", moving = false, filter = 0f, level = SkyCloudQuality.High },
                new Phase { name = "still_after", moving = false, filter = s_Filter, level = SkyCloudQuality.High },
                new Phase { name = "moving_before", moving = true, filter = 0f, level = SkyCloudQuality.High },
                new Phase { name = "moving_after", moving = true, filter = s_Filter, level = SkyCloudQuality.High },
                // Cinematic traces every pixel with no history: its noise pattern must stay steady.
                new Phase { name = "cinematic_still_before", moving = false, filter = 0f, level = SkyCloudQuality.Cinematic },
                new Phase { name = "cinematic_still_after", moving = false, filter = SkyCloudQualityMap.FilterFor(SkyCloudQuality.Cinematic), level = SkyCloudQuality.Cinematic },
                new Phase { name = "cinematic_moving_after", moving = true, filter = SkyCloudQualityMap.FilterFor(SkyCloudQuality.Cinematic), level = SkyCloudQuality.Cinematic },
            };
            s_Results.Clear();
            s_Failed = s_Exiting = false;
            s_Phase = -1;
            s_Rig = new SkyRenderRig();
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false) || s_Phases != null) return;
            SessionState.EraseBool(PendingKey);
            Debug.LogError("AGES-FAIL sky.playcheck: the check's state was lost by a domain reload");
            if (Application.isBatchMode) EditorApplication.Exit(1);
        }

        static void Update()
        {
            if (s_Exiting)
            {
                if (!EditorApplication.isPlaying) Finish();
                return;
            }
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            try
            {
                if (s_Demo == null && !Begin()) return;
                Step();
            }
            catch (Exception e)
            {
                s_Failed = true;
                Debug.LogError($"AGES-FAIL sky.playcheck: {e}");
                Leave();
            }
        }

        static bool Begin()
        {
            s_Phase++;
            if (s_Phase == 0 && GraphicsSettings.currentRenderPipeline != s_Rig.Asset)
                throw new InvalidOperationException("Play mode is not rendering with the rig's URP asset");
            if (s_Phase >= s_Phases.Count)
            {
                MeasureCost();
                Leave();
                return false;
            }
            Time.captureFramerate = Fps;
            s_Demo = s_Rig.BuildDemo();
            s_Clouds = s_Demo.AddClouds();
            s_Clouds.noiseFilter = s_Phases[s_Phase].filter;
            s_Clouds.cloudQuality = s_Phases[s_Phase].level;
            s_Demo.SetSun(40f, 60f);
            Pose(0f);
            s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { hideFlags = HideFlags.HideAndDontSave };
            s_Target.Create();
            s_Demo.camera.targetTexture = s_Target;
            s_Demo.camera.enabled = false;
            s_Image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            s_Frames.Clear();
            s_Frame = 0;
            return true;
        }

        // Looking up from near the ground; a moving camera walks and turns.
        static void Pose(float seconds)
        {
            bool moving = s_Phases[Mathf.Max(s_Phase, 0)].moving;
            var t = s_Demo.camera.transform;
            t.position = new Vector3(moving ? seconds * 1.5f : 0f, 2f, 0f);
            t.rotation = Quaternion.Euler(-65f, moving ? seconds * 12f : 0f, 0f);
            s_Demo.camera.fieldOfView = 70f;
        }

        static void Step()
        {
            float seconds = s_Frame / (float)Fps;
            Pose(seconds);
            s_Demo.environment.TimeOverride = 2.0 + seconds;
            s_Demo.environment.Tick();
            s_Demo.camera.Render();
            AsyncGPUReadback.WaitAllRequests();
            if (s_Frame >= Settle) s_Frames.Add(Read());
            if (++s_Frame < Settle + Captured) return;

            var phase = s_Phases[s_Phase];
            var result = new Result
            {
                phase = phase,
                spatial = Spatial(s_Frames),
                flicker = phase.moving ? float.NaN : Flicker(s_Frames),
                history = s_Demo.environment.CloudHistoryFrames,
            };
            s_Results.Add(result);
            File.WriteAllBytes(Path.Combine(s_Dir, $"play_{phase.name}.png"), Encode(s_Frames[s_Frames.Count - 1]));
            Debug.Log($"AGES-PASS sky.playcheck {phase.name}: spatial noise {result.spatial * 100f:F2}%, flicker " +
                      (phase.moving ? "n/a" : $"{result.flicker * 100f:F2}%") + $", history kept for {result.history} frames");
            EndPhase();
        }

        static Color[] Read()
        {
            var active = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0, false);
            RenderTexture.active = active;
            return s_Image.GetPixels();
        }

        static byte[] Encode(Color[] pixels)
        {
            var t = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            t.SetPixels(pixels);
            t.Apply();
            var bytes = t.EncodeToPNG();
            UnityEngine.Object.DestroyImmediate(t);
            return bytes;
        }

        static float Luma(Color c) => 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;

        // Mean distance of a pixel from the mean of its 3x3 neighbourhood, over the mean brightness.
        static float Spatial(List<Color[]> frames)
        {
            double sum = 0, mean = 0;
            long count = 0;
            foreach (var f in frames)
                for (int y = 1; y < Height - 1; y += 2)
                    for (int x = 1; x < Width - 1; x += 2)
                    {
                        float c = Luma(f[y * Width + x]), n = 0f;
                        for (int j = -1; j <= 1; j++)
                            for (int i = -1; i <= 1; i++)
                                if (i != 0 || j != 0) n += Luma(f[(y + j) * Width + x + i]);
                        sum += Mathf.Abs(c - n / 8f);
                        mean += c;
                        count++;
                    }
            return (float)(sum / Math.Max(mean, 1e-6));
        }

        // Mean over the pixels of their standard deviation over the frames, over the mean brightness.
        static float Flicker(List<Color[]> frames)
        {
            double sum = 0, mean = 0;
            long count = 0;
            for (int p = 0; p < Width * Height; p += 3)
            {
                double m = 0, q = 0;
                foreach (var f in frames)
                {
                    float l = Luma(f[p]);
                    m += l;
                    q += l * l;
                }
                m /= frames.Count;
                sum += Math.Sqrt(Math.Max(q / frames.Count - m * m, 0));
                mean += m;
                count++;
            }
            return (float)(sum / Math.Max(mean, 1e-6));
        }

        static void EndPhase()
        {
            s_Demo.Destroy();
            s_Demo = null;
            if (s_Target != null)
            {
                s_Target.Release();
                UnityEngine.Object.DestroyImmediate(s_Target);
            }
            if (s_Image != null) UnityEngine.Object.DestroyImmediate(s_Image);
            s_Target = null;
            s_Image = null;
        }

        // Milliseconds per frame at 1080p with and without the filter, a still camera.
        static void MeasureCost()
        {
            Time.captureFramerate = 0;
            var demo = s_Rig.BuildDemo();
            var clouds = demo.AddClouds();
            demo.SetSun(40f, 60f);
            demo.camera.transform.position = new Vector3(0f, 2f, 0f);
            demo.camera.transform.rotation = Quaternion.Euler(-65f, 0f, 0f);
            s_Big = new RenderTexture(1920, 1080, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { hideFlags = HideFlags.HideAndDontSave };
            s_Big.Create();
            demo.camera.targetTexture = s_Big;
            demo.camera.enabled = false;
            var sw = new Stopwatch();
            var gpu = UnityEngine.Profiling.Recorder.Get("AGES Sky Cloud Denoise");
            gpu.enabled = true;
            s_Cost = "";
            foreach (var level in new[] { SkyCloudQuality.High, SkyCloudQuality.Cinematic })
            {
            clouds.cloudQuality = level;
            var off = new List<double>();
            var on = new List<double>();
            var gpuNs = new List<long>();
            for (int round = 0; round < 12; round++)
                foreach (bool filtered in new[] { false, true })
                {
                    clouds.noiseFilter = filtered ? SkyCloudQualityMap.FilterFor(level) : 0f;
                    for (int i = 0; i < 12; i++)
                    {
                        demo.environment.TimeOverride = 2.0 + i / 30.0;
                        demo.environment.Tick();
                        sw.Restart();
                        demo.camera.Render();
                        AsyncGPUReadback.Request(s_Big, 0, 0, 1, 0, 1, 0, 1, TextureFormat.RGBA32).WaitForCompletion();
                        sw.Stop();
                        if (i >= 4) (filtered ? on : off).Add(sw.Elapsed.TotalMilliseconds);
                        if (i >= 4 && filtered && gpu.isValid) gpuNs.Add(gpu.gpuElapsedNanoseconds);
                    }
                }
            off.Sort();
            on.Sort();
            double medianOff = off[off.Count / 2], medianOn = on[on.Count / 2];
            gpuNs.Sort();
            double filterGpu = gpuNs.Count > 0 ? gpuNs[gpuNs.Count / 2] / 1.0e6 : -1;
            s_Cost += $"{level} {level} 1080p frame {medianOff:F2} ms without the filter, {medianOn:F2} ms with it (difference {medianOn - medianOff:F2} ms); ";
            }
            // The filter alone: dispatched once and nine times, the difference over eight.
            foreach (var level in new[] { SkyCloudQuality.High, SkyCloudQuality.Cinematic })
            {
                clouds.cloudQuality = level;
                clouds.noiseFilter = SkyCloudQualityMap.FilterFor(level);
                var once = new List<double>();
                var many = new List<double>();
                for (int round = 0; round < 12; round++)
                    foreach (int repeat in new[] { 1, 9 })
                    {
                        SkyCloudQualityMap.DebugRepeat = repeat;
                        for (int i = 0; i < 10; i++)
                        {
                            demo.environment.TimeOverride = 2.0 + i / 30.0;
                            demo.environment.Tick();
                            sw.Restart();
                            demo.camera.Render();
                            AsyncGPUReadback.Request(s_Big, 0, 0, 1, 0, 1, 0, 1, TextureFormat.RGBA32).WaitForCompletion();
                            sw.Stop();
                            if (i >= 4) (repeat == 1 ? once : many).Add(sw.Elapsed.TotalMilliseconds);
                        }
                    }
                SkyCloudQualityMap.DebugRepeat = 1;
                once.Sort();
                many.Sort();
                s_Cost += $"{level} filter dispatch {(many[many.Count / 2] - once[once.Count / 2]) / 8.0:F3} ms; ";
            }
            Debug.Log("AGES-PASS sky.playcheck cost: " + s_Cost);
            s_Big.Release();
            UnityEngine.Object.DestroyImmediate(s_Big);
            demo.Destroy();
        }

        static void Leave()
        {
            Time.captureFramerate = 0;
            s_Exiting = true;
            EditorApplication.ExitPlaymode();
        }

        static void Finish()
        {
            EditorApplication.update -= Update;
            SessionState.EraseBool(PendingKey);
            s_Rig?.Dispose();
            s_Rig = null;
            s_Phases = null;
            if (!s_Failed)
            {
                try { Verdict(); }
                catch (Exception e) { s_Failed = true; Debug.LogError("AGES-FAIL sky.playcheck: " + e.Message); }
            }
            // With AGES_SKY_PLAY_VALIDATE set, the validators follow in the same run.
            if (Environment.GetEnvironmentVariable("AGES_SKY_PLAY_VALIDATE") == "1" && !AgesSkyValidators.RunChecks()) s_Failed = true;
            if (Application.isBatchMode) EditorApplication.Exit(s_Failed ? 1 : 0);
        }

        static Result Find(string name) => s_Results.Find(r => r.phase.name == name);

        static void Verdict()
        {
            var sb = Find("still_before");
            var sa = Find("still_after");
            var mb = Find("moving_before");
            var ma = Find("moving_after");
            var cb = Find("cinematic_still_before");
            var ca = Find("cinematic_still_after");
            var cm = Find("cinematic_moving_after");
            if (sb == null || sa == null || mb == null || ma == null || cb == null || ca == null || cm == null) throw new InvalidOperationException("a phase did not finish");
            string summary =
                $"still: speckle {sb.spatial * 100f:F2}% -> {sa.spatial * 100f:F2}%, flicker {sb.flicker * 100f:F2}% -> {sa.flicker * 100f:F2}%; " +
                $"moving: speckle {mb.spatial * 100f:F2}% -> {ma.spatial * 100f:F2}%; history {sb.history}/{mb.history} frames; " +
                $"cinematic: speckle {cb.spatial * 100f:F2}% -> {ca.spatial * 100f:F2}% (moving {cm.spatial * 100f:F2}%), still flicker {cb.flicker * 100f:F2}% -> {ca.flicker * 100f:F2}%; {s_Cost}";
            Debug.Log("AGES summary sky.playcheck " + summary);
            // The history must survive: still and moving, nearly every captured frame had it.
            if (sb.history < Captured || mb.history < Captured) throw new InvalidOperationException("the cloud history is reset: " + summary);
            if (!(sa.spatial <= sb.spatial) || !(ma.spatial <= mb.spatial))
                throw new InvalidOperationException("the filter adds speckle: " + summary);
            // Cinematic has no history to average the noise: the filter must take most of it out.
            if (ca.spatial > 0.015f || cm.spatial > 0.015f) throw new InvalidOperationException("Cinematic speckle is above 1.5%: " + summary);
            if (!(ca.spatial < cb.spatial * 0.45f) || !(cm.spatial < cb.spatial * 0.5f))
                throw new InvalidOperationException("the filter leaves Cinematic grainy: " + summary);
            // Cinematic must be at least as steady as Desktop on a still camera.
            if (!(cb.flicker <= sb.flicker + 0.005f)) throw new InvalidOperationException("Cinematic flickers more than High: " + summary);
            Debug.Log("AGES-PASS sky.playcheck: " + summary);
        }
    }
}
