// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: nav validator and managed tests, then the demo scene in Play mode (still frames and
// frames for the video), then the window screenshots.
//   AGES_RECORD=<folder> Unity -batchmode -force-vulkan -executeMethod Ages.Samples.Nav.EditorTools.NavDemoRecorder.Run
// AGES_FRAMES=<folder> receives the still frames, AGES_VIDEO=<file.mp4> the video.
using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using Ages.EditorKit;
using Ages.Nav.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Samples.Nav.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class NavDemoRecorder
    {
        const string PendingKey = "Ages.NavDemo.Record";
        const string WindowsKey = "Ages.NavDemo.Windows";
        const string FailKey = "Ages.NavDemo.Failed";
        const int Fps = 30, Width = 1920, Height = 1080, WarmUp = 10, Seconds = 45;
        static readonly int[] StillSeconds = { 6, 16, 30 };
        const int OverheadSecond = 16;
        static Camera s_Overhead;

        static RenderTexture s_Target;
        static Texture2D s_Pixels;
        static NavDemo s_Demo;
        static Camera s_Camera;
        static int s_Frame = -1, s_LastPlayerFrame = -1;
        static string s_Folder, s_Frames;

        public static void Run()
        {
            bool ok = NavValidation.RunChecks();
            ok &= RunManagedTests();
            SessionState.SetBool(FailKey, !ok);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        // The editor-mode tests of the package, run by reflection (NUnit's own runner needs a second launch).
        static bool RunManagedTests()
        {
            bool ok = true;
            int passed = 0, failed = 0;
            var tests = Type.GetType("Ages.Nav.Editor.Tests.NavManagedTests, Ages.Nav.Editor.Tests");
            if (tests == null) { Debug.Log("AGES-FAIL nav.managed-tests: type not found"); return false; }
            var instance = Activator.CreateInstance(tests);
            foreach (var m in tests.GetMethods(BindingFlags.Public | BindingFlags.Instance))
            {
                if (m.GetCustomAttributes(false).Length == 0 || m.GetCustomAttribute(Type.GetType("NUnit.Framework.TestAttribute, nunit.framework")) == null) continue;
                try { m.Invoke(instance, null); passed++; Debug.Log($"AGES-PASS nav.test.{m.Name}"); }
                catch (Exception e) { failed++; ok = false; Debug.Log($"AGES-FAIL nav.test.{m.Name} {e.InnerException?.Message ?? e.Message}"); }
            }
            Debug.Log($"nav managed tests: {passed} passed, {failed} failed");
            return ok;
        }

        // Shadows and anti-aliasing for the video (owner's demo settings).
        static void ConfigureRenderPipeline()
        {
            var data = ScriptableObject.CreateInstance<UniversalRendererData>();
            var asset = UniversalRenderPipelineAsset.Create(data);
            asset.shadowDistance = 55f;
            asset.shadowCascadeCount = 4;
            asset.cascade4Split = new Vector3(0.08f, 0.22f, 0.5f);
            asset.mainLightShadowmapResolution = 4096;
            var so = new SerializedObject(asset);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3; // High
            so.ApplyModifiedPropertiesWithoutUndo();
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false) && !SessionState.GetBool(WindowsKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying)
            {
                if (SessionState.GetBool(WindowsKey, false) && !EditorApplication.isPlayingOrWillChangePlaymode)
                {
                    SessionState.EraseBool(WindowsKey);
                    EditorApplication.update -= Update;
                    Debug.Log($"nav demo done, window captures next (earlier failures: {SessionState.GetBool(FailKey, false)})");
                    AgesWindowCapture.CaptureDocs(); // exits the editor itself
                }
                return;
            }
            EditorApplication.QueuePlayerLoopUpdate();
            try { Step(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Finish(1);
            }
        }

        static void Step()
        {
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            if (s_Frame < 0) Begin();
            int shot = s_Frame++ - WarmUp;
            if (shot < 0) return;
            Capture(Path.Combine(s_Folder, $"frame_{shot:00000}.png"));
            foreach (int s in StillSeconds)
                if (shot == s * Fps)
                {
                    File.Copy(Path.Combine(s_Folder, $"frame_{shot:00000}.png"), Path.Combine(s_Frames, $"nav-v4-t{s:00}s.png"), true);
                    Debug.Log($"nav demo still t={s}s: {s_Demo.Status()}");
                }
            if (shot == OverheadSecond * Fps)
            {
                s_Demo.MarkStuck();
                s_Demo.ShowPaths = true;
                s_Demo.RefreshPaths();
                Capture(Path.Combine(s_Frames, "nav-v4-overhead-navmesh-paths.png"), s_Overhead);
                s_Demo.HidePaths();
            }
            if (shot == 2 * Fps) Verdict("doorway.open", s_Demo.DoorwayCheck(false));
            if (shot == 16 * Fps) Verdict("doorway.closed", s_Demo.DoorwayCheck(true));
            if (shot + 1 < Seconds * Fps) return;
            Debug.Log($"AGES-PASS nav.demo ran {Seconds}s: {s_Demo.Status()}");
            Verdict("agents.on-navmesh", s_Demo.OffMesh == 0 ? null : $"{s_Demo.OffMesh} agent frames off the mesh (worst {s_Demo.WorstOffMesh:0.00} m)");
            Verdict("agents.outside-walls", s_Demo.InWall == 0 ? null : $"{s_Demo.InWall} agent frames inside a wall or pillar");
            int n = s_Demo.Agents.Count;
            Debug.Log($"nav demo trips: {s_Demo.FirstTripsReached} of {n} agents reached their first goal (slowest {s_Demo.LongestFirstTrip:0.0} s), " +
                      $"{s_Demo.TripsReached} trips reached, {s_Demo.TripsFailed} ended short or blocked, {s_Demo.TripsTimedOut} over {NavDemo.TripLimit:0} s; " +
                      $"longest stall {s_Demo.LongestStall:0.0} s, {s_Demo.StalledAgents} agents stalled over {NavDemo.StallLimit:0} s");
            Verdict("agents.reach-goal", s_Demo.FirstTripsReached == n && s_Demo.TripsFailed == 0 && s_Demo.TripsTimedOut == 0 && s_Demo.LongestFirstTrip <= NavDemo.TripLimit
                ? null : $"{s_Demo.FirstTripsReached}/{n} first trips reached, {s_Demo.TripsFailed} failed, {s_Demo.TripsTimedOut} timed out");
            Debug.Log($"nav demo stuck: {s_Demo.StuckAgents} agents flagged, {s_Demo.StuckFlags} flags (no 0.3 m progress in {NavDemo.ProgressWindow} s)\n{s_Demo.StuckReport()}");
            Verdict("agents.no-stuck", s_Demo.StuckFlags == 0 ? null : $"{s_Demo.StuckAgents} agents flagged stuck, {s_Demo.StuckFlags} flags");
            Verdict("agents.no-stall", s_Demo.StalledAgents == 0 ? null : $"{s_Demo.StalledAgents} agents stalled, longest {s_Demo.LongestStall:0.0} s");
            Finish(s_Failed ? 1 : 0);
        }

        static bool s_Failed;
        static void Verdict(string id, string problem)
        {
            if (problem != null) s_Failed = true;
            Debug.Log(problem == null ? $"AGES-PASS nav.demo.{id}" : $"AGES-FAIL nav.demo.{id} {problem}");
        }

        static void Begin()
        {
            s_Folder = Environment.GetEnvironmentVariable("AGES_RECORD") ?? "Temp/nav-frames";
            s_Frames = Environment.GetEnvironmentVariable("AGES_FRAMES") ?? "Temp/nav-stills";
            Directory.CreateDirectory(s_Folder);
            Directory.CreateDirectory(s_Frames);
            Time.captureFramerate = Fps;
            ConfigureRenderPipeline(); // in Play mode: the asset lives only in memory

            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.38f, 0.42f, 0.5f);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.25f;
            sun.color = new Color(1f, 0.96f, 0.9f);
            sun.shadows = LightShadows.Soft;
            sun.shadowStrength = 1f;
            sun.transform.rotation = Quaternion.Euler(52f, -35f, 0f);

            var camGo = new GameObject("Camera") { tag = "MainCamera" };
            s_Camera = camGo.AddComponent<Camera>();
            s_Camera.clearFlags = CameraClearFlags.SolidColor;
            s_Camera.backgroundColor = new Color(0.04f, 0.05f, 0.07f);
            s_Camera.fieldOfView = 52f;
            s_Camera.nearClipPlane = 0.3f;
            s_Camera.farClipPlane = 120f;
            camGo.transform.SetPositionAndRotation(new Vector3(0f, 31f, -25f), Quaternion.Euler(51f, 0f, 0f));
            var extra = camGo.AddComponent<UniversalAdditionalCameraData>();
            extra.renderShadows = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;

            var ovGo = new GameObject("Overhead");
            s_Overhead = ovGo.AddComponent<Camera>();
            s_Overhead.enabled = false;
            s_Overhead.clearFlags = CameraClearFlags.SolidColor;
            s_Overhead.backgroundColor = s_Camera.backgroundColor;
            s_Overhead.fieldOfView = 45f;
            ovGo.transform.SetPositionAndRotation(new Vector3(0f, 46f, 0f), Quaternion.Euler(90f, 0f, 0f));
            var ovExtra = ovGo.AddComponent<UniversalAdditionalCameraData>();
            ovExtra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            ovExtra.antialiasingQuality = AntialiasingQuality.High;

            s_Demo = new GameObject("Demo").AddComponent<NavDemo>();
            s_Demo.Build();
            s_Frame = 0;
        }

        static void Capture(string path, Camera camera = null)
        {
            camera = camera != null ? camera : s_Camera;
            if (s_Target == null)
            {
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            if (!RenderPipeline.SupportsRenderRequest(camera, request)) throw new InvalidOperationException("render requests are not supported");
            RenderPipeline.SubmitRenderRequest(camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
            File.WriteAllBytes(path, s_Pixels.EncodeToPNG());
        }

        static void Finish(int code)
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            var video = Environment.GetEnvironmentVariable("AGES_VIDEO");
            if (!string.IsNullOrEmpty(video))
            {
                Directory.CreateDirectory(Path.GetDirectoryName(video));
                var p = Process.Start(new ProcessStartInfo("ffmpeg",
                    $"-y -loglevel error -framerate {Fps} -i \"{Path.Combine(s_Folder, "frame_%05d.png")}\" -c:v libx264 -preset slow -crf 17 -pix_fmt yuv420p \"{video}\"")
                { UseShellExecute = false });
                p.WaitForExit();
                Debug.Log($"{(p.ExitCode == 0 ? "AGES-PASS" : "AGES-FAIL")} nav.video {video}");
                if (p.ExitCode != 0) code = 1;
            }
            if (SessionState.GetBool(FailKey, false)) code = 1;
            Debug.Log($"{(code == 0 ? "AGES-PASS" : "AGES-FAIL")} nav.run exit code {code}");
            if (Application.isBatchMode)
            {
                if (Environment.GetEnvironmentVariable("AGES_NO_WINDOWS") == "1") { EditorApplication.Exit(code); return; }
                SessionState.SetBool(WindowsKey, true);
                EditorApplication.update += Update;
                EditorApplication.ExitPlaymode();
            }
        }
    }
}
