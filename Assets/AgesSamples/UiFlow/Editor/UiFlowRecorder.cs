// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One batch run: the uiflow validator, then the demo scene in Play mode with its
// behaviour checks, writing every frame as PNG (encode with ffmpeg), then the
// package's editor window captures.
// AGES_RECORD=<folder> -batchmode -force-vulkan -executeMethod Ages.Samples.UiFlow.UiFlowRecorder.Run
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.UiFlow;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Samples.UiFlow
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class UiFlowRecorder
    {
        const string PendingKey = "Ages.UiFlow.Record", ValidatorKey = "Ages.UiFlow.ValidatorOk";
        const string Root = "Assets/AgesSamples/UiFlow";
        const int Fps = 30, Width = 1920, Height = 1080;

        static RenderTexture s_Target, s_Ui;
        static Texture2D s_Pixels, s_UiPixels;
        static int s_Frame = -3, s_LastPlayerFrame = -1;

        static string Folder => Environment.GetEnvironmentVariable("AGES_RECORD") ?? "native/build/video_frames/uiflow";

        public static void Run()
        {
            try
            {
                var validator = Type.GetType("Ages.UiFlow.Tests.UiFlowValidator, Ages.UiFlow.Tests", true);
                bool ok = (bool)validator.GetMethod("RunAll").Invoke(null, null);
                SessionState.SetBool(ValidatorKey, ok);
                BuildScene();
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

        static Material Persist(string name, Color colour)
        {
            var path = $"{Root}/{name}.mat";
            var material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material != null) return material;
            material = new Material(GraphicsSettings.currentRenderPipeline.defaultShader) { color = colour };
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        static GameObject Prim(PrimitiveType type, string name, Vector3 pos, Vector3 scale, Material m)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.position = pos;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = m;
            return go;
        }

        static void BuildScene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.3f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42f, -35f, 0f);
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.42f, 0.45f, 0.5f);

            var cam = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            cam.fieldOfView = 38f;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.55f, 0.65f, 0.78f);
            cam.transform.position = new Vector3(0f, 3.4f, -8.5f);
            cam.transform.LookAt(new Vector3(0f, 1.0f, 0f));
            var extra = cam.gameObject.AddComponent<UniversalAdditionalCameraData>();
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;

            Prim(PrimitiveType.Cube, "Ground", new Vector3(0, -0.5f, 0), new Vector3(30, 1, 30), Persist("Ground", new Color(0.36f, 0.42f, 0.34f)));
            var pillar = Persist("Pillar", new Color(0.8f, 0.8f, 0.85f));
            for (int i = 0; i < 4; i++)
            {
                float x = (i % 2 == 0 ? -1 : 1) * (i < 2 ? 4.2f : 6.5f);
                Prim(PrimitiveType.Cylinder, "Pillar " + i, new Vector3(x, 1.5f, 2f + 2.5f * (i / 2)), new Vector3(0.9f, 1.5f, 0.9f), pillar);
            }
            var cube = Prim(PrimitiveType.Cube, "Spinner", new Vector3(0, 1.3f, 0), new Vector3(1.8f, 1.8f, 1.8f), Persist("Spinner", new Color(0.95f, 0.45f, 0.12f)));

            // The UI draws into a texture; the recorder lays it over the camera image.
            var rtPath = Root + "/UiFlowUi.renderTexture";
            AssetDatabase.DeleteAsset(rtPath);
            var rt = new RenderTexture(Width, Height, 0, RenderTextureFormat.ARGB32) { name = "UiFlowUi" };
            AssetDatabase.CreateAsset(rt, rtPath);
            var panelPath = Root + "/UiFlowPanel.asset";
            AssetDatabase.DeleteAsset(panelPath);
            var panel = ScriptableObject.CreateInstance<PanelSettings>();
            panel.targetTexture = rt;
            panel.scaleMode = PanelScaleMode.ConstantPixelSize;
            panel.scale = 1.8f;
            panel.clearColor = true;
            panel.colorClearValue = new Color(0, 0, 0, 0);
            AssetDatabase.CreateAsset(panel, panelPath);

            var host = new GameObject("UI Flow Player");
            host.AddComponent<UIDocument>().panelSettings = panel;
            host.AddComponent<AgesUiFlowPlayer>();
            var demo = host.AddComponent<UiFlowDemo>();
            demo.view = cam;
            demo.spinner = cube.transform;
            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, Root + "/UiFlowDemo.unity");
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
            try { Step(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Finish(1);
            }
        }

        // High-quality shadows for the render, on a copy of the pipeline asset (nothing saved).
        static void Quality()
        {
            var copy = Object.Instantiate((UniversalRenderPipelineAsset)(QualitySettings.renderPipeline ?? GraphicsSettings.defaultRenderPipeline));
            var so = new SerializedObject(copy);
            so.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            so.FindProperty("m_ShadowCascadeCount").intValue = 4;
            so.FindProperty("m_ShadowDistance").floatValue = 30f;
            so.FindProperty("m_SoftShadowsSupported").boolValue = true;
            so.FindProperty("m_SoftShadowQuality").intValue = 3;
            so.ApplyModifiedPropertiesWithoutUndo();
            QualitySettings.renderPipeline = copy;
        }

        static void Step()
        {
            if (Time.frameCount == s_LastPlayerFrame) return;
            s_LastPlayerFrame = Time.frameCount;
            var demo = Object.FindAnyObjectByType<UiFlowDemo>();
            if (s_Frame < 0)
            {
                if (s_Frame == -3)
                {
                    Quality();
                    Time.captureFramerate = Fps;
                    Directory.CreateDirectory(Folder);
                    s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                    s_Ui = demo.GetComponent<UIDocument>().panelSettings.targetTexture;
                    s_Pixels = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
                    s_UiPixels = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
                }
                Render(demo.view); // the first renders come out dark: throw a few away
                s_Frame++;
                return;
            }
            Render(demo.view);
            File.WriteAllBytes(Path.Combine(Folder, $"frame_{s_Frame:00000}.png"), s_Pixels.EncodeToPNG());
            float seconds = float.TryParse(Environment.GetEnvironmentVariable("AGES_RECORD_SECONDS"), out var s) ? s : UiFlowDemo.Seconds;
            if (++s_Frame < Mathf.RoundToInt(seconds * Fps)) return;
            bool all = SessionState.GetBool(ValidatorKey, false);
            foreach (var (ok, what) in demo.results)
            {
                Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} uiflow play: {what}");
                all &= ok;
            }
            Debug.Log($"{(all ? "AGES-PASS" : "AGES-FAIL")} uiflow recorder: validator and {demo.results.Count} play checks");
            Finish(all ? 0 : 1);
        }

        static void Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = s_Target };
            RenderPipeline.SubmitRenderRequest(camera, request);
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            s_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = s_Ui;
            s_UiPixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = previous;
            Composite();
            s_Pixels.Apply();
        }

        // The UI panel is premultiplied over a transparent clear: out = ui + scene * (1 - ui.a).
        static void Composite()
        {
            var scene = s_Pixels.GetRawTextureData<byte>();
            var ui = s_UiPixels.GetRawTextureData<byte>();
            for (int i = 0; i < scene.Length; i += 4)
            {
                int a = ui[i + 3];
                if (a == 0) continue;
                int inv = 255 - a;
                for (int c = 0; c < 3; c++)
                    scene[i + c] = (byte)Mathf.Min(255, ui[i + c] + (scene[i + c] * inv + 127) / 255);
                scene[i + 3] = 255;
            }
        }

        static void Finish(int code)
        {
            SessionState.EraseBool(PendingKey);
            EditorApplication.update -= Update;
            Time.captureFramerate = 0;
            Debug.Log("uiflow recorder done, code " + code);
            // The editor window shots run in this same Play session and exit the editor.
            var type = typeof(Ages.EditorKit.AgesWindowCapture);
            SessionState.SetBool("Ages.Capture.Failed", code != 0);
            SessionState.SetBool("Ages.Capture.Pending", true);
            var update = type.GetMethod("Update", BindingFlags.NonPublic | BindingFlags.Static);
            EditorApplication.update += (EditorApplication.CallbackFunction)Delegate.CreateDelegate(typeof(EditorApplication.CallbackFunction), update);
        }
    }
}
