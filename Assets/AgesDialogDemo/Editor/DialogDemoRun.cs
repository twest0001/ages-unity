// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): the validator, then in Play mode the scripted demo
// with its checks, stills and video frames under Library/DialogDemo/, then
// screenshots of the dialogue editor windows.
//   -executeMethod Ages.Dialog.Demo.DialogDemoRun.Run
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using Ages.Dialog;
using Ages.Dialog.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Dialog.Demo
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // editor-only batch state
    public static class DialogDemoRun
    {
        const int Fps = 30;
        const float Seconds = 38.5f;
        const string Pending = "Ages.DialogDemo.Pending", Failures = "Ages.DialogDemo.Failures", Passes = "Ages.DialogDemo.Passes";

        static DialogDemoScene s_Demo;
        static int s_Job, s_Wait;

        static void Check(string name, bool ok, string detail = "")
        {
            string key = ok ? Passes : Failures;
            SessionState.SetInt(key, SessionState.GetInt(key, 0) + 1);
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {name} {detail}");
        }

        public static void Run()
        {
            SessionState.SetInt(Passes, 0);
            SessionState.SetInt(Failures, 0);
            Application.logMessageReceived += OnLog;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            try { Check("dialog.validator", DialogueValidation.RunChecks()); }
            catch (Exception e) { Check("dialog.validator", false, e.ToString()); }
            Application.logMessageReceived -= OnLog;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            SessionState.SetBool(Pending, true);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        // Counts the validator's own lines into the totals.
        static void OnLog(string message, string stack, LogType type)
        {
            if (message.StartsWith("AGES-PASS dialog.") && !message.StartsWith("AGES-PASS dialog.validator"))
                SessionState.SetInt(Passes, SessionState.GetInt(Passes, 0) + 1);
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(Pending, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            try
            {
                if (s_Demo == null)
                {
                    if (Time.frameCount < 3) return;
                    Record();
                    PrepareShots();
                    s_Job = -1;
                    NextShot();
                    return;
                }
                if (++s_Wait < 20) return;
                SaveShot();
                NextShot();
            }
            catch (Exception e)
            {
                Check("dialog.demo", false, e.ToString());
                Finish();
            }
        }

        static void Finish()
        {
            SessionState.SetBool(Pending, false);
            EditorApplication.update -= Update;
            s_Demo?.Dispose();
            Debug.Log($"AGES-DONE dialog | {SessionState.GetInt(Passes, 0)} passed, {SessionState.GetInt(Failures, 0)} failed");
            EditorApplication.Exit(SessionState.GetInt(Failures, 0) == 0 ? 0 : 1);
        }

        // ---- the demo ----------------------------------------------------------

        static UniversalRenderPipelineAsset Pipeline()
        {
            var data = Object.Instantiate(AssetDatabase.LoadAssetAtPath<UniversalRendererData>("Assets/Settings/VG_URP_Renderer.asset"));
            data.rendererFeatures.Clear();
            data.renderingMode = RenderingMode.ForwardPlus;
            var asset = Object.Instantiate(AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>("Assets/Settings/VG_URP.asset"));
            var so = new SerializedObject(asset);
            var list = so.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            so.FindProperty("m_MainLightShadowsSupported").boolValue = true;
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_ShadowDistance").floatValue = 32f;
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.High;
            so.ApplyModifiedPropertiesWithoutUndo();
            return asset;
        }

        struct Step
        {
            public float at;
            public int pick;   // choice to highlight then take
            public Action check;
        }

        static void Record()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            var pipeline = Pipeline();
            GraphicsSettings.defaultRenderPipeline = pipeline;
            QualitySettings.renderPipeline = pipeline;
            ShaderUtil.allowAsyncCompilation = false;

            var demo = s_Demo = new DialogDemoScene();
            demo.BuildAssets();
            demo.BuildScene();
            var runner = demo.runner;
            var target = new RenderTexture(DialogDemoScene.Width, DialogDemoScene.Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            var pixels = new Texture2D(DialogDemoScene.Width, DialogDemoScene.Height, TextureFormat.RGB24, false);
            demo.camera.targetTexture = target;

            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/DialogDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");

            uint Node() { DialogueWorld.TryGetInfo(runner.Instance, out var i); return i.node_id; }
            ulong NodeAsset() { DialogueWorld.TryGetInfo(runner.Instance, out var i); return i.node_asset_id; }
            string Where() => $"(node {Node()}, {runner.Status}, gold {runner.GetInt("gold")}, apples {runner.GetInt("apples")})";

            Check("dialog.demo.start", runner.StartDialogue("start") && Node() == 1 && runner.Options.Count == 3, Where());
            var steps = new Queue<Step>(new[]
            {
                new Step { at = 5.2f, pick = 0, check = () => Check("dialog.demo.linked_asset",
                    NodeAsset() == demo.gossip.Id && runner.CurrentLine.speaker == "Guard", Where()) },
                new Step { at = 9.2f, pick = 0, check = () => Check("dialog.demo.link_return",
                    NodeAsset() == demo.gate.Id && Node() == 3, Where()) },
                new Step { at = 12.4f, pick = 0, check = () => Check("dialog.demo.locked_choice",
                    Node() == 4 && runner.Options.Count == 3 && !runner.Options[0].available, Where()) },
                new Step { at = 16.2f, pick = 1, check = () => Check("dialog.demo.effects",
                    Node() == 5 && runner.GetInt("gold") == 7 && runner.GetInt("apples") == 2 && !runner.Options[0].available, Where()) },
                new Step { at = 22.6f, pick = 1, check = () => Check("dialog.demo.requirement_unlocks",
                    runner.GetInt("gold") == 10 && runner.Options[0].available, Where()) },
                new Step { at = 26.2f, pick = 0, check = () => Check("dialog.demo.waits_for_task",
                    runner.Status == DialogueStatus.WaitingForTask && Node() == 7 && runner.GetInt("gold") == 0
                    && demo.openGate.pending != null, Where()) },
                new Step { at = 33.2f, pick = 0, check = () => Check("dialog.demo.ends",
                    demo.ended == DialogueEndReason.Completed, Where()) },
            });
            var stills = new Queue<float>(new[] { 3.2f, 7.6f, 14.6f, 20f, 25.2f, 28.4f });
            bool swapped = false, opened = false;
            int still = 0, frames = (int)(Seconds * Fps);

            for (int f = 0; f < frames; f++)
            {
                float t = f / (float)Fps;
                if (steps.Count > 0)
                {
                    var step = steps.Peek();
                    if (t >= step.at - 0.9f) { demo.highlight = step.pick; demo.highlightAt = step.at - 0.9f; }
                    if (t >= step.at)
                    {
                        steps.Dequeue();
                        demo.highlight = -1;
                        demo.Tick(t); // line timing starts from here
                        if (!runner.Choose(step.pick)) Check("dialog.demo.choose", false, $"at {t:0.0} {Where()}");
                        step.check();
                    }
                }
                if (!swapped && t >= 18.6f)
                {
                    swapped = true;
                    uint node = Node();
                    int options = runner.Options.Count;
                    var record = HotSwap.Swap(DialogueWorld.Name);
                    runner.Sync();
                    bool ok = record != null && record.Succeeded && Node() == node && runner.Options.Count == options
                              && runner.GetInt("gold") == 7;
                    Check("dialog.demo.hot_swap", ok, Where());
                    demo.ShowBanner("Native library hot-swapped mid-conversation",
                        ok ? "same node, same variables, same choices" : "FAILED");
                }
                if (runner.Status == DialogueStatus.WaitingForTask)
                {
                    demo.gateOpen = Mathf.SmoothStep(0, 1, (t - 26.5f) / 2.6f);
                    if (!opened && t >= 29.4f)
                    {
                        opened = true;
                        demo.openGate.pending.Complete();
                        Check("dialog.demo.task_completes", runner.Status == DialogueStatus.WaitingForChoice && Node() == 8, Where());
                    }
                }

                demo.Tick(t);
                Canvas.ForceUpdateCanvases();
                var request = new RenderPipeline.StandardRequest { destination = target };
                RenderPipeline.SubmitRenderRequest(demo.camera, request);
                if (f == 0) RenderPipeline.SubmitRenderRequest(demo.camera, request); // first frame warms up
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, DialogDemoScene.Width, DialogDemoScene.Height), 0, 0);
                RenderTexture.active = null;
                var png = pixels.EncodeToPNG();
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", png);
                if (stills.Count > 0 && t >= stills.Peek())
                {
                    stills.Dequeue();
                    File.WriteAllBytes($"{output}/stills/still_{++still}.png", png);
                }
            }
            Check("dialog.demo.script_complete", steps.Count == 0 && opened && still == 6, $"{frames} frames, {still} stills");

            demo.camera.targetTexture = null;
            target.Release();
            GraphicsSettings.defaultRenderPipeline = oldDefault;
            QualitySettings.renderPipeline = oldQuality;
        }

        // ---- editor window screenshots -------------------------------------------

        struct Shot
        {
            public string name;
            public int width, height;
            public Func<VisualElement, Object> build; // returns what to destroy afterwards
        }

        static List<Shot> s_Shots;
        static GameObject s_Host;
        static RenderTexture s_Rt;
        static PanelSettings s_Panel;
        static Object s_Built;

        static Func<VisualElement, Object> Inspector(Object target) => host =>
        {
            var editor = Editor.CreateEditor(target);
            var ui = editor.CreateInspectorGUI();
            ui.Bind(editor.serializedObject);
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            scroll.Add(ui);
            host.Add(scroll);
            return editor;
        };

        static void PrepareShots()
        {
            // A conversation stopped at the locked toll choice, so the windows have something to show.
            var runner = s_Demo.runner;
            runner.Release();
            bool ok = runner.StartDialogue("start") && runner.Choose(1);
            Check("dialog.demo.debugger_state", ok && !runner.Options[0].available);
            s_Shots = new List<Shot>
            {
                new Shot { name = "debugger", width = 1100, height = 720, build = host =>
                {
                    var window = ScriptableObject.CreateInstance<DialogueDebuggerWindow>();
                    window.BuildInto(host);
                    return window;
                } },
                new Shot { name = "asset-inspector", width = 520, height = 1200, build = Inspector(s_Demo.gate) },
                new Shot { name = "runner-inspector", width = 520, height = 520, build = Inspector(runner) },
            };
        }

        static void NextShot()
        {
            if (s_Host != null) Object.DestroyImmediate(s_Host);
            if (s_Built != null) Object.DestroyImmediate(s_Built);
            if (s_Panel != null) Object.DestroyImmediate(s_Panel);
            if (s_Rt != null) { s_Rt.Release(); Object.DestroyImmediate(s_Rt); }
            s_Wait = 0;
            if (++s_Job >= s_Shots.Count) { Finish(); return; }
            var shot = s_Shots[s_Job];
            s_Rt = new RenderTexture(shot.width, shot.height, 24, RenderTextureFormat.ARGB32);
            s_Rt.Create();
            s_Panel = ScriptableObject.CreateInstance<PanelSettings>();
            s_Panel.targetTexture = s_Rt;
            s_Panel.themeStyleSheet = AssetDatabase.LoadAssetAtPath<ThemeStyleSheet>(
                "Packages/com.twest.ages.editor/Editor/Capture/AgesCapture.tss");
            s_Panel.scaleMode = PanelScaleMode.ConstantPixelSize;
            s_Panel.scale = 1;
            s_Panel.clearColor = true;
            s_Panel.colorClearValue = new Color32(56, 56, 56, 255);
            s_Host = new GameObject("capture");
            var document = s_Host.AddComponent<UIDocument>();
            document.panelSettings = s_Panel;
            var host = new VisualElement();
            host.style.width = shot.width;
            host.style.height = shot.height;
            var sheet = typeof(AgesWindowCapture).GetMethod("EditorCommonSheet", BindingFlags.Static | BindingFlags.NonPublic)
                ?.Invoke(null, new object[] { true }) as StyleSheet;
            if (sheet != null) host.styleSheets.Add(sheet);
            host.AddToClassList("unity-theme-dark");
            s_Built = shot.build(host);
            document.rootVisualElement.Add(host);
        }

        static void SaveShot()
        {
            var shot = s_Shots[s_Job];
            var folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                                      "Videos/ages/dialog/gui-2026-12-11");
            Directory.CreateDirectory(folder);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Rt;
            var texture = new Texture2D(s_Rt.width, s_Rt.height, TextureFormat.RGB24, false);
            texture.ReadPixels(new Rect(0, 0, s_Rt.width, s_Rt.height), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes(Path.Combine(folder, shot.name + ".png"), texture.EncodeToPNG());
            Object.DestroyImmediate(texture);
            Check("dialog.gui." + shot.name, true, folder);
        }
    }
}
