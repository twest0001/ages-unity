// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): validator, example materials compiled to shaders, a small
// scene with bound instances, image checks, stills and video frames under Library/MaterialsDemo/.
//   -executeMethod Ages.Materials.Demo.MaterialsDemoRun.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using Ages.Materials.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace Ages.Materials.Demo
{
    public static class MaterialsDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const string Folder = "Assets/AgesMaterialsDemo/";
        const string Examples = "Assets/AgesMaterialExamples/";
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else
            {
                _failures++;
                Debug.LogError($"AGES-FAIL {name} | {detail}");
            }
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                AssetDatabase.DeleteAsset("Assets/AgesMaterialExamples"); // rebuilt so example edits show up
                AgesMaterialExamples.Create();
                AssetDatabase.Refresh();
                Check("materials.validator", AgesMaterialsValidators.RunChecks() == 0, "layouts, library, example materials compile to shaders");
                AssetDatabase.SaveAssets();
                if (Environment.GetEnvironmentVariable("AGES_NO_VIDEO") != "1") Record();
            }
            catch (Exception e)
            {
                Check("materials.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE materials | {_failures} failures");
            // AGES_CHAIN=1: the combined batch runner (Assets/AgesBatch) reads the failure count itself and exits once.
            if (Environment.GetEnvironmentVariable("AGES_CHAIN") != "1") EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static void Pipeline(out UniversalRenderPipelineAsset asset)
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.ForwardPlus;
            data.rendererFeatures.Clear();
            EditorUtility.SetDirty(data);

            asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var so = new SerializedObject(asset);
            so.FindProperty("m_RendererDataList").arraySize = 1;
            so.FindProperty("m_RendererDataList").GetArrayElementAtIndex(0).objectReferenceValue = data;
            so.FindProperty("m_DefaultRendererIndex").intValue = 0;
            void Set(string name, Action<SerializedProperty> set)
            {
                var p = so.FindProperty(name);
                if (p == null) Debug.LogWarning("AGES-INFO urp asset has no property " + name);
                else set(p);
            }
            Set("m_MainLightShadowsSupported", p => p.boolValue = true);
            Set("m_MainLightShadowmapResolution", p => p.intValue = 4096);
            Set("m_ShadowCascadeCount", p => p.intValue = 4);
            Set("m_ShadowDistance", p => p.floatValue = 30f);
            Set("m_Cascade4Split", p => p.vector3Value = new Vector3(0.08f, 0.2f, 0.45f));
            Set("m_SoftShadowsSupported", p => p.boolValue = true);
            Set("m_SoftShadowQuality", p => p.intValue = 3);
            Set("m_SupportsHDR", p => p.boolValue = true);
            so.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
        }

        static Material Lit(string name, Color color, float smoothness)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static readonly List<AgesMaterialBinder> Binders = new List<AgesMaterialBinder>();
        static Light _sun;
        static Camera _camera;
        static Vector3[] _centres;

        static void Scene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var sky = new Material(Shader.Find("Skybox/Procedural")) { name = "DemoSky" };
            sky.SetFloat("_AtmosphereThickness", 1.0f);
            AssetDatabase.CreateAsset(sky, Folder + "DemoSky.mat");
            RenderSettings.skybox = sky;
            RenderSettings.ambientMode = AmbientMode.Skybox;
            RenderSettings.defaultReflectionMode = DefaultReflectionMode.Skybox;
            RenderSettings.reflectionIntensity = 1f;

            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.name = "Floor";
            floor.transform.position = new Vector3(0, -0.5f, 0f);
            floor.transform.localScale = new Vector3(60f, 1f, 40f);
            floor.GetComponent<Renderer>().sharedMaterial = Lit("Floor", new Color(0.42f, 0.42f, 0.4f), 0.15f);

            string[] names = { "CarPaint", "CarPaint", "RustedMetal", "WetStone", "Velvet" };
            _centres = new Vector3[names.Length];
            for (int i = 0; i < names.Length; i++)
            {
                var go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
                go.name = $"{names[i]} {i}";
                _centres[i] = new Vector3((i - 2) * 2.3f, 0.95f, 0f);
                go.transform.position = _centres[i];
                go.transform.localScale = Vector3.one * 1.9f;
                var binder = go.AddComponent<AgesMaterialBinder>();
                binder.material = AssetDatabase.FindAssets("t:AgesLayeredMaterial", new[] { Examples.TrimEnd('/') })
                    .Select(g => AssetDatabase.LoadAssetAtPath<AgesLayeredMaterial>(AssetDatabase.GUIDToAssetPath(g)))
                    .First(m => m.name.StartsWith(names[i]));
                if (i == 1) binder.overrides.Add(new MaterialOverride { path = new[] { 0 }, attribute = LayerAttribute.BaseColor, value = new Vector4(0.02f, 0.1f, 0.45f, 0) });
                binder.enabled = false; // the instance is created in OnEnable, which ran before the material was set
                binder.enabled = true;
                Binders.Add(binder);
            }

            var sunObject = new GameObject("Sun");
            _sun = sunObject.AddComponent<Light>();
            _sun.type = LightType.Directional;
            _sun.intensity = 3.2f;
            _sun.color = new Color(1f, 0.96f, 0.9f);
            _sun.shadows = LightShadows.Soft;
            _sun.shadowStrength = 1f;
            _sun.shadowBias = 0.5f; _sun.shadowNormalBias = 0.6f;
            RenderSettings.sun = _sun;
            SetTime(0f);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            _camera = cameraObject.AddComponent<Camera>();
            _camera.transform.position = new Vector3(0f, 2.0f, -10.5f);
            _camera.transform.LookAt(new Vector3(0f, 0.9f, 0f));
            _camera.fieldOfView = 38f;
            _camera.nearClipPlane = 0.1f;
            _camera.farClipPlane = 80f;
            _camera.allowHDR = true;
            var data = _camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tonemapping = profile.Add<Tonemapping>(true);
            tonemapping.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tonemapping, profile);
            var volume = new GameObject("Volume").AddComponent<Volume>();
            volume.sharedProfile = profile;
            DynamicGI.UpdateEnvironment();
            EditorSceneManager.SaveScene(scene, Folder + "MaterialsDemo.unity");
        }

        /// <summary>The sun sweeps across and the second car's paint changes hue, all through instance overrides.</summary>
        static void SetTime(float t)
        {
            _sun.transform.rotation = Quaternion.Euler(38f, Mathf.Lerp(-55f, 25f, Mathf.Clamp01(t / Seconds)), 0f);
            var binder = Binders[1];
            var color = Color.HSVToRGB(Mathf.Repeat(0.6f + t / Seconds, 1f), 0.85f, 0.55f).linear;
            binder.overrides[0] = new MaterialOverride { path = new[] { 0 }, attribute = LayerAttribute.BaseColor, value = new Vector4(color.r, color.g, color.b, 0) };
            binder.ApplyOverrides();
        }

        static RenderTexture _target;
        static Texture2D _pixels, _one;
        static readonly Stopwatch Watch = new Stopwatch();

        static double Render()
        {
            var request = new RenderPipeline.StandardRequest { destination = _target };
            Watch.Restart();
            RenderPipeline.SubmitRenderRequest(_camera, request);
            RenderTexture.active = _target;
            _one.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
            Watch.Stop();
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
            return Watch.Elapsed.TotalMilliseconds;
        }

        static Color At(int sphere, float dx = 0f, float dy = 0f)
        {
            var p = _camera.WorldToScreenPoint(_centres[sphere]);
            return _pixels.GetPixel(Mathf.RoundToInt(p.x + dx), Mathf.RoundToInt(p.y + dy));
        }

        static float Distance(Color a, Color b) => Mathf.Abs(a.r - b.r) + Mathf.Abs(a.g - b.g) + Mathf.Abs(a.b - b.b);

        static void Record()
        {
            Pipeline(out var asset);
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
            Scene();
            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/MaterialsDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            _one = new Texture2D(1, 1, TextureFormat.RGB24, false);
            _camera.targetTexture = _target; // so WorldToScreenPoint uses the real size
            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");
            void Settle(int frames) { for (int i = 0; i < frames; i++) Render(); }

            // Image checks.
            SetTime(0f);
            Settle(8);
            bool bound = Binders.All(b => b.GetComponent<Renderer>().sharedMaterial != null
                                          && b.GetComponent<Renderer>().sharedMaterial.shader.name.StartsWith("Hidden/AGES/Materials/"));
            Check("materials.binder_swaps_shader", bound, string.Join(", ", Binders.Select(b => b.GetComponent<Renderer>().sharedMaterial.shader.name)));
            Check("materials.shaders_compile", Binders.All(b => !ShaderUtil.ShaderHasError(b.GetComponent<Renderer>().sharedMaterial.shader)), "no generated shader has errors");
            File.WriteAllBytes(output + "/check_t0.png", _pixels.EncodeToPNG());
            var a0 = At(1, -20, 20);
            var carRed = At(0, -20, 20);
            Check("materials.instances_differ", Distance(a0, carRed) > 0.15f, $"two car-paint spheres: {carRed} vs {a0}");
            SetTime(Seconds * 0.5f);
            Settle(8);
            var a1 = At(1, -20, 20);
            Check("materials.overrides_animate", Distance(a0, a1) > 0.15f, $"override colour at t0 {a0}, mid {a1}");
            var floorLit = _pixels.GetPixel(Width / 2 + 600, 120);
            Check("materials.not_black", floorLit.maxColorComponent > 0.05f && At(2).maxColorComponent > 0.02f, $"floor {floorLit}, rust {At(2)}");

            if (_failures > 0)
            {
                Debug.LogError("AGES-FAIL materials.demo | image checks failed, video skipped");
                return;
            }
            var times = new List<double>();
            float[] stillTimes = { 0f, 5f, 10f, 15f, 19f, 23.5f };
            for (int i = 0; i < stillTimes.Length; i++)
            {
                SetTime(stillTimes[i]);
                Settle(6);
                File.WriteAllBytes($"{output}/stills/still_{i}.png", _pixels.EncodeToPNG());
            }
            for (int f = 0; f < Fps * Seconds; f++)
            {
                SetTime(f / (float)Fps);
                times.Add(Render());
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
            }
            var sorted = times.OrderBy(t => t).ToArray();
            Check("materials.video_frames", sorted.Length == Fps * Seconds,
                  $"{sorted.Length} frames, render ms median {sorted[sorted.Length / 2]:0.0}, 95th {sorted[sorted.Length * 95 / 100]:0.0}");
        }
    }
}
