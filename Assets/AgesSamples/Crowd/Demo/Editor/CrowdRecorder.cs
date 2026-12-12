// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: the crowd validator, the packaged sample scene, the demo in Play
// mode with its behaviour checks (every frame written as PNG, encode with ffmpeg),
// a picture of the debugger window, then the sample scene in Play mode.
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.Crowd.CrowdRecorder.Run
using System;
using System.IO;
using System.Reflection;
using Ages.Crowd;
using Ages.Crowd.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Samples.Crowd
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class CrowdRecorder
    {
        const string PendingKey = "Ages.Crowd.Record", FailKey = PendingKey + ".Fails";
        const string Root = "Assets/AgesSamples/Crowd", SampleScene = Root + "/CrowdSample.unity";
        const int Fps = 30, Width = 1920, Height = 1080;

        static RenderTexture s_Target, s_Panel;
        static Texture2D s_Pixels;
        static CrowdDemo s_Demo;
        static RenderPipelineAsset s_Pipeline;
        static int s_Frame = -3, s_LastPlayerFrame = -1, s_PanelWait = -1, s_SampleFrames = -1;
        static Vector3[] s_SampleStart;

        static string Folder => Environment.GetEnvironmentVariable("AGES_RECORD") ?? "native/build/video_frames/crowd";

        static void Report(bool ok, string what)
        {
            if (!ok) SessionState.SetInt(FailKey, SessionState.GetInt(FailKey, 0) + 1);
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} crowd {what}");
        }

        public static void Run()
        {
            try
            {
                SessionState.SetInt(FailKey, 0);
                Report(Ages.Crowd.Editor.CrowdValidation.Validate(), "validator");
                try { CrowdSample.Create(); Report(File.Exists(SampleScene), "sample: scene builds and cooks"); }
                catch (Exception e) { Debug.LogException(e); Report(false, "sample: scene builds and cooks"); }

                ShaderUtil.allowAsyncCompilation = false;
                var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                new GameObject("Crowd Demo").AddComponent<CrowdDemo>();
                EditorSceneManager.SaveScene(scene, Root + "/Demo/CrowdDemo.unity");
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(1);
                return;
            }
            SessionState.SetBool(PendingKey, true);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            try
            {
                if (Time.frameCount == s_LastPlayerFrame) return;
                s_LastPlayerFrame = Time.frameCount;
                if (s_SampleFrames >= 0) Sample();
                else Demo();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Report(false, "play run threw");
                Finish();
            }
        }

        // 4096 shadow map, 4 cascades, high soft shadows, on a copy of the project's pipeline asset.
        static void Quality()
        {
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("URP is not the render pipeline");
            var copy = Object.Instantiate(current);
            copy.mainLightShadowmapResolution = 4096;
            copy.shadowCascadeCount = 4;
            copy.shadowDistance = 65f;
            copy.msaaSampleCount = 1;
            copy.renderScale = 1f;
            var so = new SerializedObject(copy);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3;
            so.ApplyModifiedPropertiesWithoutUndo();
            s_Pipeline = QualitySettings.renderPipeline;
            QualitySettings.renderPipeline = copy;
        }

        static void Demo()
        {
            if (s_Demo == null)
            {
                Quality();
                Time.captureFramerate = Fps;
                s_Demo = Object.FindAnyObjectByType<CrowdDemo>();
                return;
            }
            if (s_Frame < 0)
            {
                // The first renders come out dark: throw a few away.
                Directory.CreateDirectory(Folder);
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                s_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
                var data = s_Demo.View.GetUniversalAdditionalCameraData();
                data.renderPostProcessing = true;
                data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
                data.antialiasingQuality = AntialiasingQuality.High;
                s_Demo.Present();
                Render(s_Demo.View);
                s_Frame++;
                return;
            }
            int total = Mathf.RoundToInt(CrowdDemo.Seconds * Fps);
            if (s_Frame < total)
            {
                s_Demo.Present();
                Render(s_Demo.View);
                File.WriteAllBytes(Path.Combine(Folder, $"frame_{s_Frame:00000}.png"), s_Pixels.EncodeToPNG());
                if (s_Frame == 15 * Fps) OpenDebugger();
                if (++s_Frame < total) return;
            }
            if (s_PanelWait > 0) { s_PanelWait--; return; }
            foreach (var (ok, what) in s_Demo.Results()) Report(ok, "play: " + what);
            Report(CrowdSystem.Handle.SaveState().Length > 0, "play: state saves");
            // The packaged sample, with its own spawner, presenter and traffic light.
            Object.DestroyImmediate(s_Demo.gameObject);
            EditorSceneManager.LoadSceneInPlayMode(SampleScene, new LoadSceneParameters(LoadSceneMode.Single));
            s_SampleFrames = 0;
        }

        static void Sample()
        {
            s_SampleFrames++;
            if (s_SampleFrames < 3) return;
            var spawner = Object.FindAnyObjectByType<CrowdSpawner>();
            if (spawner == null || spawner.Agents == null)
            {
                if (s_SampleFrames > 60) { Report(false, "sample: spawner never spawned"); Finish(); }
                return;
            }
            if (s_SampleStart != null && s_SampleFrames < 150) return;
            spawner.world.FinishFrame();
            var now = new Vector3[spawner.Agents.Length];
            for (int i = 0; i < now.Length; i++)
                if (spawner.world.TryGetState(spawner.Agents[i], out var s)) now[i] = CrowdSystem.Vec(s.position);
            if (s_SampleStart == null) { s_SampleStart = now; return; }
            int walked = 0;
            for (int i = 0; i < now.Length; i++)
                if (Vector3.Distance(now[i], s_SampleStart[i]) > 1f) walked++;
            Report(walked > now.Length * 3 / 4, $"sample: {walked} of {now.Length} agents walked more than 1 m in Play mode");
            Finish();
        }

        // Batch mode does not draw editor windows: the window is built into a UI Toolkit
        // panel that renders to a texture, with the live demo behind it.
        static void OpenDebugger()
        {
            try
            {
                const int w = 520, h = 560;
                s_Panel = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32);
                s_Panel.Create();
                var panel = ScriptableObject.CreateInstance<PanelSettings>();
                panel.targetTexture = s_Panel;
                panel.themeStyleSheet = AssetDatabase.LoadAssetAtPath<ThemeStyleSheet>("Packages/com.twest.ages.editor/Editor/Capture/AgesCapture.tss");
                panel.scaleMode = PanelScaleMode.ConstantPixelSize;
                panel.clearColor = true;
                panel.colorClearValue = new Color32(56, 56, 56, 255);
                var document = new GameObject("capture").AddComponent<UIDocument>();
                document.panelSettings = panel;
                var host = new VisualElement();
                host.style.width = w;
                host.style.height = h;
                var util = typeof(EditorWindow).Assembly.GetType("UnityEditor.UIElements.UIElementsEditorUtility");
                const BindingFlags F = BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public;
                if (util?.GetMethod("GetCommonDarkStyleSheet", F, null, Type.EmptyTypes, null)?.Invoke(null, null) is StyleSheet sheet)
                    host.styleSheets.Add(sheet);
                host.AddToClassList("unity-theme-dark");
                var theme = typeof(AgesWindow).GetField("s_ThemeOverride", BindingFlags.Static | BindingFlags.NonPublic);
                theme.SetValue(null, (bool?)true);
                var window = ScriptableObject.CreateInstance<CrowdDebuggerWindow>();
                try { window.BuildInto(host); }
                finally { theme.SetValue(null, null); }
                document.rootVisualElement.Add(host);
                window.Refresh();
                s_PanelWait = 30;
                EditorApplication.update += SaveDebugger;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Report(false, "debugger window builds");
            }
        }

        static int s_PanelTicks;

        static void SaveDebugger()
        {
            if (++s_PanelTicks < 20) return;
            EditorApplication.update -= SaveDebugger;
            var previous = RenderTexture.active;
            RenderTexture.active = s_Panel;
            var texture = new Texture2D(s_Panel.width, s_Panel.height, TextureFormat.RGB24, false);
            texture.ReadPixels(new Rect(0, 0, s_Panel.width, s_Panel.height), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes(Path.Combine(Folder, "gui-crowd-debugger.png"), texture.EncodeToPNG());
            Report(true, "debugger window builds and was captured");
        }

        static void Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            s_Pixels.Apply();
            RenderTexture.active = previous;
        }

        static void Finish()
        {
            int failures = SessionState.GetInt(FailKey, 0);
            QualitySettings.renderPipeline = s_Pipeline;
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            Debug.Log($"AGES crowd run finished, {failures} failed");
            EditorApplication.Exit(failures == 0 ? 0 : 1);
        }
    }
}
