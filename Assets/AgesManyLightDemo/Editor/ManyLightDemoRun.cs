// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): shader gate, validators, EditMode tests, demo scene,
// image checks, stills and video frames under Library/ManyLightDemo/.
//   -executeMethod Ages.ManyLight.Demo.ManyLightDemoRun.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.ManyLight;
using Ages.ManyLight.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.ManyLight.Demo
{
    public static class ManyLightDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24, LightCount = 400;
        const string Folder = "Assets/AgesManyLightDemo/";
        const string Package = "Packages/com.twest.ages.manylight/";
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
                Shaders();
                if (_failures > 0) throw new Exception("shader gate failed, stopping early");
                Check("manylight.validators", AgesManyLightValidators.RunChecks() == 0, "layouts, quality, frame source");
                Tests();
                Record();
            }
            catch (Exception e)
            {
                Check("manylight.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE manylight | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static bool Compiles(ComputeShader shader, int kernel, string[] keywords)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                new object[] { shader, kernel, keywords, GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
            foreach (var message in info.Messages ?? new ShaderMessage[0])
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    Debug.LogError($"{shader.name}: {message.message} {message.file}:{message.line}");
            return info.ShaderData != null && info.ShaderData.Length > 0;
        }

        static void Shaders()
        {
            // The gate must be able to fail.
            const string broken = Folder + "BrokenGate.compute";
            File.WriteAllText(broken, "#pragma kernel K\n[numthreads(1,1,1)] void K() { undefined_thing = 1; }\n");
            AssetDatabase.ImportAsset(broken, ImportAssetOptions.ForceSynchronousImport);
            Check("manylight.shader_gate_can_fail", !Compiles(AssetDatabase.LoadAssetAtPath<ComputeShader>(broken), 0, new string[0]), "broken kernel rejected");
            AssetDatabase.DeleteAsset(broken);

            int compiled = 0, bad = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:ComputeShader", new[] { Package + "Shaders" }))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                var text = File.ReadAllText(path);
                var kernels = text.Split('\n').Where(l => l.StartsWith("#pragma kernel ")).Select(l => l.Substring(15).Trim()).ToArray();
                for (int k = 0; k < kernels.Length; k++)
                {
                    compiled++;
                    if (Compiles(shader, k, new string[0])) continue;
                    bad++;
                    Debug.LogError($"kernel failed: {path} {kernels[k]}");
                }
            }
            var composite = AssetDatabase.LoadAssetAtPath<Shader>(Package + "Shaders/Unity/Resources/AgesManyLight/AgesMLComposite.shader");
            var material = new Material(composite);
            for (int pass = 0; pass < material.passCount; pass++) ShaderUtil.CompilePass(material, pass, true);
            Check("manylight.shaders", bad == 0 && compiled >= 12 && !ShaderUtil.ShaderHasError(composite),
                  $"{compiled} kernels, {bad} failed, composite error {ShaderUtil.ShaderHasError(composite)}");
            Object.DestroyImmediate(material);
        }

        sealed class Results : ICallbacks
        {
            public int passed, failed;
            public void RunStarted(ITestAdaptor tests) { }
            public void RunFinished(ITestResultAdaptor result) { passed = result.PassCount; failed = result.FailCount; }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor result)
            {
                if (result.FailCount > 0 && !result.HasChildren) Debug.LogError($"test failed: {result.FullName}: {result.Message}");
            }
        }

        static void Tests()
        {
            var results = new Results();
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            api.RegisterCallbacks(results);
            api.Execute(new ExecutionSettings(new Filter
            {
                testMode = TestMode.EditMode,
                assemblyNames = new[] { "Ages.ManyLight.Tests.Editor" },
            }) { runSynchronously = true });
            Check("manylight.editmode_tests", results.passed > 0 && results.failed == 0, $"{results.passed} passed, {results.failed} failed");
        }

        static Material Lit(string name, Color color, float smoothness)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static void Solid(PrimitiveType type, Vector3 position, Vector3 scale, float yaw, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.isStatic = false;
            go.transform.SetPositionAndRotation(position, Quaternion.Euler(0f, yaw, 0f));
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
        }

        static AgesManyLightRendererFeature Pipeline(out UniversalRenderPipelineAsset asset)
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.renderingMode = RenderingMode.DeferredPlus;
            data.rendererFeatures.Clear();
            var feature = ScriptableObject.CreateInstance<AgesManyLightRendererFeature>();
            feature.name = "AGES Many Lights";
            // Without inline ray tracing the screen trace is the only shadow, so let it run far.
            feature.quality.traceMaxDistance = 5f;
            feature.quality.traceIterations = 96;
            feature.quality.traceDepthThicknessNoRays = 0.06f;
            feature.quality.maxLightsPerCell = 128;
            feature.quality.gridSlices = 48;
            feature.quality.gridMaxDistance = 45f;
            AssetDatabase.AddObjectToAsset(feature, data);
            data.rendererFeatures.Add(feature);
            data.SetDirty();
            EditorUtility.SetDirty(data);

            asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            var serialized = new SerializedObject(asset);
            var list = serialized.FindProperty("m_RendererDataList");
            list.arraySize = 1;
            list.GetArrayElementAtIndex(0).objectReferenceValue = data;
            serialized.FindProperty("m_DefaultRendererIndex").intValue = 0;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            feature.Create();
            return feature;
        }

        static ManyLightDemo Scene(out Camera camera)
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.012f, 0.013f, 0.018f);
            RenderSettings.skybox = null;
            RenderSettings.reflectionIntensity = 0f;

            var floor = Lit("Floor", new Color(0.55f, 0.55f, 0.55f), 0.45f);
            var stone = Lit("Stone", new Color(0.6f, 0.58f, 0.54f), 0.2f);
            Solid(PrimitiveType.Cube, new Vector3(0f, -0.5f, 0f), new Vector3(36f, 1f, 24f), 0f, floor);
            Solid(PrimitiveType.Cube, new Vector3(0f, 2f, 12f), new Vector3(36f, 4f, 0.5f), 0f, stone);
            Solid(PrimitiveType.Cube, new Vector3(-18f, 2f, 0f), new Vector3(0.5f, 4f, 24f), 0f, stone);
            Solid(PrimitiveType.Cube, new Vector3(18f, 2f, 0f), new Vector3(0.5f, 4f, 24f), 0f, stone);
            for (int x = -3; x <= 3; x++)
                for (int z = -2; z <= 2; z++)
                {
                    var at = new Vector3(x * 4.6f, 0f, z * 3.8f);
                    switch (((x + z) % 3 + 3) % 3)
                    {
                        case 0: Solid(PrimitiveType.Cylinder, at + Vector3.up * 1.1f, new Vector3(0.55f, 1.1f, 0.55f), 0f, stone); break;
                        case 1: Solid(PrimitiveType.Cube, at + Vector3.up * 0.45f, new Vector3(1.3f, 0.9f, 0.5f), 31f * x + 17f * z, stone); break;
                        default: Solid(PrimitiveType.Sphere, at + Vector3.up * 0.55f, Vector3.one * 1.1f, 0f, stone); break;
                    }
                }

            // Thin screens between the rows: they cast the long shadows.
            for (int x = -3; x <= 2; x++)
                for (int z = -2; z <= 1; z++)
                    Solid(PrimitiveType.Cube, new Vector3(x * 4.6f + 2.3f, 0.7f, z * 3.8f + 1.9f),
                          new Vector3(2.2f, 1.4f, 0.18f), (x + z) % 2 == 0 ? 20f : -35f, stone);

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0f, 12.5f, -17f);
            camera.transform.LookAt(new Vector3(0f, 0f, -0.5f));
            camera.fieldOfView = 50f;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 80f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.allowHDR = true;
            camera.GetUniversalAdditionalCameraData().renderPostProcessing = true;
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AssetDatabase.CreateAsset(profile, Folder + "DemoVolume.asset");
            var tonemapping = profile.Add<Tonemapping>(true);
            tonemapping.mode.value = TonemappingMode.ACES;
            AssetDatabase.AddObjectToAsset(tonemapping, profile);
            var volume = new GameObject("Volume").AddComponent<Volume>();
            volume.sharedProfile = profile;

            var root = new GameObject("Lights").AddComponent<ManyLightDemo>();
            for (int i = 0; i < LightCount; i++)
            {
                var light = new GameObject("Light " + i).AddComponent<AgesManyLightSource>();
                light.transform.SetParent(root.transform, false);
                bool spot = i % 4 == 3;
                light.type = spot ? AgesManyLightType.Spot : AgesManyLightType.Point;
                light.color = Color.HSVToRGB(Mathf.Repeat(i * 0.618034f, 1f), 0.75f, 1f);
                light.intensity = spot ? 5f : 1.2f;
                light.range = spot ? 4f : 2.6f;
                light.innerAngle = 18f;
                light.outerAngle = 32f;
                light.sourceRadius = 0.05f;
                light.castShadows = true;
            }
            root.SetTime(0f);
            EditorSceneManager.SaveScene(scene, Folder + "ManyLightDemo.unity");
            return root;
        }

        static RenderTexture _target;
        static Texture2D _pixels, _one;
        static readonly Stopwatch Watch = new Stopwatch();

        /// <summary>Renders one frame and returns its time, submit to GPU done.</summary>
        static double Render(Camera camera)
        {
            var request = new RenderPipeline.StandardRequest { destination = _target };
            Watch.Restart();
            RenderPipeline.SubmitRenderRequest(camera, request);
            RenderTexture.active = _target;
            _one.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
            Watch.Stop();
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
            return Watch.Elapsed.TotalMilliseconds;
        }

        static double Brightness()
        {
            var data = _pixels.GetPixelData<Color32>(0);
            double sum = 0;
            var raw = _pixels.GetRawTextureData<byte>();
            for (int i = 0; i < raw.Length; i += 7) sum += raw[i];
            return sum / (raw.Length / 7);
        }

        static void Record()
        {
            var feature = Pipeline(out var asset);
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
            var demo = Scene(out var camera);
            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/ManyLightDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");

            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            _one = new Texture2D(1, 1, TextureFormat.RGB24, false);

            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}, inline ray tracing {SystemInfo.supportsInlineRayTracing}");
            void Settle(int frames) { for (int i = 0; i < frames; i++) Render(camera); }

            // Image checks at one frozen time.
            Settle(24);
            double lit = Brightness();
            var stats = AgesManyLightRendererFeature.Stats;
            File.WriteAllBytes(output + "/check_on.png", _pixels.EncodeToPNG());
            Check("manylight.passes_ran", stats.lightsInView > 100, $"{stats.lightsInView} lights in view, hardware rays {stats.hardwareRays}, history {stats.historyValid}, {stats.bufferBytes >> 20} MiB");
            Check("manylight.native_source", AgesManyLightFrames.Source != null && AgesManyLightFrames.Source.GetType().Name == "AgesManyLightNativeSource",
                  AgesManyLightFrames.Source == null ? "managed stand-in in use" : AgesManyLightFrames.Source.GetType().Name);

            feature.SetActive(false);
            Settle(4);
            double off = Brightness();
            feature.SetActive(true);
            Check("manylight.lights_the_scene", lit > off + 8, $"mean {off:0.0} off, {lit:0.0} on");

            var sources = demo.GetComponentsInChildren<AgesManyLightSource>();
            foreach (var s in sources) s.castShadows = false;
            Settle(24);
            double unshadowed = Brightness();
            File.WriteAllBytes(output + "/check_noshadows.png", _pixels.EncodeToPNG());
            foreach (var s in sources) s.castShadows = true;
            Check("manylight.shadows_darken", unshadowed > lit * 1.02, $"mean {lit:0.0} shadowed, {unshadowed:0.0} unshadowed");

            // Stills first, so they can be looked at while the video renders.
            var times = new List<double>();
            float[] stillTimes = { 0f, 4f, 8f, 13f, 18f, 23f };
            for (int i = 0; i < stillTimes.Length; i++)
            {
                for (int f = 20; f >= 0; f--) { demo.SetTime(stillTimes[i] - f / (float)Fps); times.Add(Render(camera)); }
                File.WriteAllBytes($"{output}/stills/still_{i}.png", _pixels.EncodeToPNG());
                File.WriteAllText($"{output}/stills/still_{i}.txt", times[times.Count - 1].ToString("0.0", CultureInfo.InvariantCulture));
            }

            for (int f = 30; f > 0; f--) { demo.SetTime(-f / (float)Fps); Render(camera); }
            times.Clear();
            for (int f = 0; f < Fps * Seconds; f++)
            {
                demo.SetTime(f / (float)Fps);
                times.Add(Render(camera));
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
            }
            File.WriteAllLines(output + "/times.txt", times.Select(t => t.ToString("0.00", CultureInfo.InvariantCulture)));
            var sorted = times.OrderBy(t => t).ToArray();
            Check("manylight.video_frames", sorted.Length == Fps * Seconds,
                  $"{sorted.Length} frames, render ms median {sorted[sorted.Length / 2]:0.0}, 95th {sorted[sorted.Length * 95 / 100]:0.0}");
        }
    }
}
