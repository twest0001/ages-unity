// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Reflection;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;

namespace Ages.AudioMod.Sample
{
    /// <summary>
    /// One batch run: the package checks, then the demo in Play mode (its own
    /// checks, frames and audio), then pictures of the three editor windows.
    ///   -executeMethod Ages.AudioMod.Sample.AudioModDemoRun.Run -agesOut DIR
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class AudioModDemoRun
    {
        const string Key = "Ages.AudioMod.DemoRun", FailKey = Key + ".Fails";
        static AudioModDemo s_Demo;
        static int s_Wait;
        static RenderPipelineAsset s_Pipeline;

        static string Argument(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, name);
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : null;
        }

        public static void Run()
        {
            int failures = Ages.AudioMod.Editor.Validation.Check();
            failures += AgesWindows() ? 0 : 1;
            ShaderUtil.allowAsyncCompilation = false;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            SessionState.SetBool(Key, true);
            SessionState.SetInt(FailKey, failures);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        static bool AgesWindows()
        {
            bool ok = true;
            foreach (var type in new[] { typeof(EditorTools.MixingDebuggerWindow), typeof(EditorTools.MotorLabWindow), typeof(EditorTools.AudioAnalysisWindow) })
            {
                try
                {
                    var w = (AgesWindow)ScriptableObject.CreateInstance(type);
                    w.BuildInto(new VisualElement());
                    UnityEngine.Object.DestroyImmediate(w);
                    Debug.Log($"AGES-PASS audiomod window builds | {type.Name}");
                }
                catch (Exception e)
                {
                    ok = false;
                    Debug.Log($"AGES-FAIL audiomod window builds | {type.Name}: {e}");
                }
            }
            return ok;
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(Key, false)) return;
            EditorApplication.update -= Tick;
            EditorApplication.update += Tick;
        }

        // 4096 shadow map, 4 cascades, high soft shadows, on a copy of the project's pipeline asset.
        static void Quality()
        {
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("URP is not the render pipeline");
            var copy = UnityEngine.Object.Instantiate(current);
            copy.mainLightShadowmapResolution = 4096;
            copy.shadowCascadeCount = 4;
            copy.shadowDistance = 60f;
            copy.msaaSampleCount = 1;
            copy.renderScale = 1f;
            var so = new SerializedObject(copy);
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3;
            so.FindProperty("m_AdditionalLightsRenderingMode").intValue = 1;
            so.ApplyModifiedPropertiesWithoutUndo();
            s_Pipeline = QualitySettings.renderPipeline;
            QualitySettings.renderPipeline = copy;
        }

        static void Tick()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            try
            {
                if (s_Demo == null)
                {
                    Quality();
                    string o = Argument("-agesOut") ?? "native/build/video_frames/audiomod";
                    var go = new GameObject("demo");
                    s_Demo = go.AddComponent<AudioModDemo>();
                    s_Demo.frameFolder = Path.Combine(o, "frames");
                    s_Demo.wavPath = Path.Combine(o, "audio.wav");
                    s_Demo.MidRun = d => Capture(d, o);
                    return;
                }
                if (!s_Demo.Done)
                {
                    if (s_Pending.Count > 0 && ++s_Wait == 30) SaveShots();
                    return;
                }
                Finish(SessionState.GetInt(FailKey, 0) + s_Demo.Failures);
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL audiomod demo | " + e);
                Finish(1);
            }
        }

        static void Finish(int failures)
        {
            QualitySettings.renderPipeline = s_Pipeline;
            SessionState.SetBool(Key, false);
            EditorApplication.update -= Tick;
            Debug.Log($"AGES audiomod demo finished, {failures} failed");
            EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        // ------------------------------------------------------ window pictures
        // Batch mode does not draw editor windows: each is built into a UI Toolkit
        // panel that renders to a texture, with the live demo behind it.

        const BindingFlags Hidden = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;

        static void Set(object o, string field, object value) => o.GetType().GetField(field, Hidden).SetValue(o, value);

        sealed class Shot
        {
            public string name;
            public AgesWindow window;
            public RenderTexture rt;
            public VisualElement host;
        }

        static void Capture(AudioModDemo demo, string output)
        {
            var gui = Path.Combine(output, "gui");
            Directory.CreateDirectory(gui);

            // A clip with clear beats for the analysis window.
            int rate = 48000;
            var data = new float[rate * 4];
            var random = new System.Random(2);
            for (int i = 0; i < data.Length; i++)
            {
                float beat = i / (float)rate % 0.5f, level = 0.2f + 0.2f * (i / (rate / 2) % 4);
                data[i] = level * Mathf.Exp(-beat * 9f) * ((float)random.NextDouble() * 2f - 1f);
            }
            var clip = AudioClip.Create("beats", data.Length, 1, rate, false);
            clip.SetData(data, 0);
            var analysis = ScriptableObject.CreateInstance<AudioAnalysisAsset>();
            analysis.name = "beats analysis (meter)";
            analysis.clip = clip;
            analysis.kind = AnalyzerKind.Meter;
            analysis.Analyze();

            var shots = new[]
            {
                Open<EditorTools.MixingDebuggerWindow>("mixing-debugger", 560, 900, w => { }),
                Open<EditorTools.MotorLabWindow>("motor-lab", 560, 640, w => { Set(w, "_model", demo.Model); Set(w, "_throttle", 1f); }),
                Open<EditorTools.AudioAnalysisWindow>("audio-analysis", 700, 520, w => Set(w, "_asset", analysis)),
            };
            var motor = shots[1].window;
            motor.GetType().GetMethod("Restart", Hidden).Invoke(motor, null);

            // Fill the live plots, then give the panels frames to draw.
            int ticks = 0;
            var watch = System.Diagnostics.Stopwatch.StartNew();
            void Step()
            {
                if (ticks++ < 200)
                {
                    Set(motor, "_speed", Mathf.PingPong(ticks * 0.35f, 28f));
                    Set(motor, "_lastTime", EditorApplication.timeSinceStartup - 0.033);
                }
                foreach (var s in shots) s.window.Refresh();
            }
            for (int i = 0; i < 200; i++) Step();
            // Show the speed the plot ended on.
            var sliders = shots[1].host.Query<Slider>().ToList();
            sliders[sliders.Count - 1].SetValueWithoutNotify((float)motor.GetType().GetField("_speed", Hidden).GetValue(motor));
            foreach (var s in shots) s_Pending.Add(s);
            s_Folder = gui;
        }

        static readonly System.Collections.Generic.List<Shot> s_Pending = new System.Collections.Generic.List<Shot>();
        static string s_Folder;

        /// <summary>Writes the window pictures once the panels have rendered.</summary>
        public static void SaveShots()
        {
            foreach (var s in s_Pending)
            {
                var previous = RenderTexture.active;
                RenderTexture.active = s.rt;
                var texture = new Texture2D(s.rt.width, s.rt.height, TextureFormat.RGB24, false);
                texture.ReadPixels(new Rect(0, 0, s.rt.width, s.rt.height), 0, 0);
                RenderTexture.active = previous;
                File.WriteAllBytes(Path.Combine(s_Folder, s.name + ".png"), texture.EncodeToPNG());
                Debug.Log($"AGES-PASS audiomod window picture | {s.name}.png");
            }
            s_Pending.Clear();
        }

        static Shot Open<T>(string name, int width, int height, Action<T> prepare) where T : AgesWindow
        {
            var rt = new RenderTexture(width, height, 24, RenderTextureFormat.ARGB32);
            rt.Create();
            var panel = ScriptableObject.CreateInstance<PanelSettings>();
            panel.targetTexture = rt;
            panel.themeStyleSheet = AssetDatabase.LoadAssetAtPath<ThemeStyleSheet>("Packages/com.twest.ages.editor/Editor/Capture/AgesCapture.tss");
            panel.scaleMode = PanelScaleMode.ConstantPixelSize;
            panel.clearColor = true;
            panel.colorClearValue = new Color32(56, 56, 56, 255);
            var document = new GameObject("capture " + name).AddComponent<UIDocument>();
            document.panelSettings = panel;
            var host = new VisualElement();
            host.style.width = width;
            host.style.height = height;
            var util = typeof(EditorWindow).Assembly.GetType("UnityEditor.UIElements.UIElementsEditorUtility");
            const BindingFlags F = BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public;
            if (util?.GetMethod("GetCommonDarkStyleSheet", F, null, Type.EmptyTypes, null)?.Invoke(null, null) is StyleSheet sheet)
                host.styleSheets.Add(sheet);
            host.AddToClassList("unity-theme-dark");
            var theme = typeof(AgesWindow).GetField("s_ThemeOverride", BindingFlags.Static | BindingFlags.NonPublic);
            theme.SetValue(null, (bool?)true);
            var window = ScriptableObject.CreateInstance<T>();
            prepare(window);
            try { window.BuildInto(host); }
            finally { theme.SetValue(null, null); }
            document.rootVisualElement.Add(host);
            return new Shot { name = name, window = window, rt = rt, host = host };
        }
    }
}
