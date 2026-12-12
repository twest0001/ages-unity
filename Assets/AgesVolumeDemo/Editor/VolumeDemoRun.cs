// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): shader gate, EditMode tests, demo scene, image checks,
// stills and video frames under Library/VolumeDemo/.
//   -executeMethod Ages.Volumetrics.Demo.VolumeDemoRun.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Volumetrics.Demo
{
    public static class VolumeDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 20, AnimFrames = 24;
        const float OldRate = 8f;   // keyframes per second of the approved demo asset (24 keyframes)
        const int NewFrames = 72;   // 24 keyframes per second; the streaming budget is raised to carry it
        static float _rate = OldRate;
        const string Folder = "Assets/AgesVolumeDemo/";
        const string Package = "Packages/com.twest.ages.volume/";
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
                Tests();
                if (Environment.GetEnvironmentVariable("AGES_NO_VIDEO") != "1") Record();
            }
            catch (Exception e)
            {
                Check("volume.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE volume | {_failures} failures");
            // AGES_CHAIN=1: the combined batch runner (Assets/AgesBatch) reads the failure count itself and exits once.
            if (Environment.GetEnvironmentVariable("AGES_CHAIN") != "1") EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static bool Compiles(ComputeShader shader, int kernel)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                new object[] { shader, kernel, new string[0], GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
            foreach (var message in info.Messages ?? new ShaderMessage[0])
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    Debug.LogError($"{shader.name}: {message.message} {message.file}:{message.line}");
            return info.ShaderData != null && info.ShaderData.Length > 0;
        }

        static void Shaders()
        {
            const string broken = Folder + "BrokenGate.compute";
            File.WriteAllText(broken, "#pragma kernel K\n[numthreads(1,1,1)] void K() { undefined_thing = 1; }\n");
            AssetDatabase.ImportAsset(broken, ImportAssetOptions.ForceSynchronousImport);
            Check("volume.shader_gate_can_fail", !Compiles(AssetDatabase.LoadAssetAtPath<ComputeShader>(broken), 0), "broken kernel rejected");
            AssetDatabase.DeleteAsset(broken);

            int compiled = 0, bad = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:ComputeShader", new[] { Package }))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                var kernels = File.ReadAllText(path).Split('\n').Where(l => l.StartsWith("#pragma kernel ")).Select(l => l.Substring(15).Trim()).ToArray();
                for (int k = 0; k < kernels.Length; k++)
                {
                    compiled++;
                    if (Compiles(shader, k)) continue;
                    bad++;
                    Debug.LogError($"kernel failed: {path} {kernels[k]}");
                }
            }
            var composite = AssetDatabase.LoadAssetAtPath<Shader>(Package + "Runtime/Resources/AgesVolumeComposite.shader");
            var material = new Material(composite);
            for (int pass = 0; pass < material.passCount; pass++) ShaderUtil.CompilePass(material, pass, true);
            bool compositeBad = ShaderUtil.ShaderHasError(composite);
            Check("volume.shaders", bad == 0 && compiled >= 3 && !compositeBad, $"{compiled} kernels, {bad} failed, composite error {compositeBad}");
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
                assemblyNames = new[] { "Ages.Volumetrics.Tests.Editor" },
            }) { runSynchronously = true });
            Check("volume.editmode_tests", results.passed > 0 && results.failed == 0, $"{results.passed} passed, {results.failed} failed");
        }

        static void Set(Object target, string property, Action<SerializedProperty> set)
        {
            var so = new SerializedObject(target);
            var p = so.FindProperty(property);
            if (p == null) { Debug.LogError("missing URP property " + property); return; }
            set(p);
            so.ApplyModifiedPropertiesWithoutUndo();
        }

        static AgesVolumetricsFeature Pipeline(out UniversalRenderPipelineAsset asset)
        {
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP_Renderer.asset", Folder + "DemoRenderer.asset");
            AssetDatabase.CopyAsset("Assets/Settings/VG_URP.asset", Folder + "DemoURP.asset");
            var data = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Folder + "DemoRenderer.asset");
            data.rendererFeatures.Clear();
            var feature = ScriptableObject.CreateInstance<AgesVolumetricsFeature>();
            feature.name = "AGES Volumetrics";
            feature.quality = AgesVolumeQualityPreset.Cinematic;
            AssetDatabase.AddObjectToAsset(feature, data);
            data.rendererFeatures.Add(feature);
            EditorUtility.SetDirty(data);

            asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Folder + "DemoURP.asset");
            Set(asset, "m_RendererDataList", p => { p.arraySize = 1; p.GetArrayElementAtIndex(0).objectReferenceValue = data; });
            Set(asset, "m_DefaultRendererIndex", p => p.intValue = 0);
            Set(asset, "m_MainLightShadowmapResolution", p => p.intValue = 4096);
            Set(asset, "m_ShadowCascadeCount", p => p.intValue = 4);
            Set(asset, "m_ShadowDistance", p => p.floatValue = 40);
            Set(asset, "m_SoftShadowsSupported", p => p.boolValue = true);
            Set(asset, "m_SoftShadowQuality", p => p.intValue = 3);
            AssetDatabase.SaveAssets();
            return feature;
        }

        static Material Lit(string name, Color color, float smoothness)
        {
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit")) { name = name };
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", smoothness);
            AssetDatabase.CreateAsset(material, Folder + name + ".mat");
            return material;
        }

        static AgesSparseVolume Puff(AgesSparseVolumeAsset asset, string name, Vector3 at, Color albedo, float density, float emission, float frame)
        {
            var go = new GameObject(name);
            go.transform.position = at;
            var v = go.AddComponent<AgesSparseVolume>();
            v.asset = asset;
            v.albedo = albedo;
            v.densityScale = density;
            v.emissionScale = emission;
            v.frame = frame;
            v.loop = true;
            return v;
        }

        static AgesSparseVolume[] _volumes;
        static float[] _offsets;

        static AgesSparseVolumeAsset _before, _after;
        static Vector3 _camBase;

        static void MoveCamera(Camera camera, float t)
        {
            camera.transform.position = _camBase + new Vector3(1.8f * Mathf.Sin(2f * Mathf.PI * t / 6f), 0.25f * Mathf.Sin(2f * Mathf.PI * t / 4f), 0f);
            camera.transform.LookAt(new Vector3(0f, 3.0f, 0f));
        }

        static AgesSparseVolumeAsset Cook(int n, float voxel, int detail, int count, float rate, string name)
        {
            var asset = AgesVolumeDemoSmoke.Get(n, n * voxel, detail, count, rate);
            Debug.Log($"AGES-INFO cooked {name}: {n}^3 at {voxel * 100f:F1} cm, {asset.CookedBytes / 1048576.0:F2} MiB, {asset.FrameCount} frames");
            return asset; // generated at load by AgesVolumeDemoSmoke: the scene stores only the recipe
        }

        // Renders three stills from the scene built in memory, reloads the saved (slim) scene, regenerates the
        // density from its recipe and renders the same stills again; the pictures must match.
        //   -executeMethod Ages.Volumetrics.Demo.VolumeDemoRun.CheckScene
        public static void CheckScene()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Shaders();
                if (_failures > 0) throw new Exception("shader gate failed, stopping early");
                Tests();
                var feature = Pipeline(out var urp);
                GraphicsSettings.defaultRenderPipeline = urp;
                QualitySettings.renderPipeline = urp;
                var camera = Scene();
                var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/VolumeDemo/scene_check");
                if (Directory.Exists(output)) Directory.Delete(output, true);
                Directory.CreateDirectory(output);
                _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
                _one = new Texture2D(1, 1, TextureFormat.RGB24, false);
                Configure(feature, true);
                float[] times = { 0f, 6f, 14f };
                var first = new List<byte[]>();
                var bytesBefore = _after.Native.ToArray();
                for (int i = 0; i < 40; i++) Render(camera);
                foreach (var t in times)
                {
                    SetTime(t);
                    for (int f = 0; f < 6; f++) Render(camera);
                    first.Add(_pixels.GetRawTextureData<byte>().ToArray());
                    File.WriteAllBytes($"{output}/before_{first.Count - 1}.png", _pixels.EncodeToPNG());
                }

                var info = new FileInfo(Folder + "VolumeDemo.unity");
                Check("volume.scene_small", info.Length < 10 * 1024 * 1024, $"{info.Length / 1024.0:F1} KiB");

                // Reload from disk with the generated density forgotten.
                AgesVolumeDemoSmoke.ClearCache();
                // A fresh process would start with an empty tile pool; the first scene's tiles would otherwise fill it.
                typeof(AgesVolumetricsWorld).GetMethod("DisposeInstance", BindingFlags.NonPublic | BindingFlags.Static)?.Invoke(null, null);
                var sw = Stopwatch.StartNew();
                EditorSceneManager.OpenScene(Folder + "VolumeDemo.unity", OpenSceneMode.Single);
                var volumes = Object.FindObjectsByType<AgesSparseVolume>(FindObjectsSortMode.None).OrderBy(v => v.name).ToArray();
                Debug.Log($"AGES-INFO scene reload with density regeneration: {sw.Elapsed.TotalSeconds:F1} s");
                _volumes = new[] { "Smoke centre", "Smoke left, thin", "Smoke right, warm" }
                    .Select(n => volumes.First(v => v.name == n)).ToArray();
                Check("volume.reload_has_density", _volumes.All(v => v.asset != null && v.asset.IsCooked), "every volume got its density");
                var reloaded = _volumes[0].asset;
                bool same = reloaded.Native.Length == bytesBefore.Length && reloaded.Native.ToArray().SequenceEqual(bytesBefore);
                Check("volume.regenerated_bytes_identical", same, $"{reloaded.Native.Length} bytes vs {bytesBefore.Length}");
                _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32); // opening a scene unloads unused textures
                _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
                _one = new Texture2D(1, 1, TextureFormat.RGB24, false);
                camera = Camera.main;
                _camBase = camera.transform.position;
                _after = reloaded;
                _rate = _after.FrameCount / 3f;
                for (int i = 0; i < 40; i++) Render(camera);
                for (int s = 0; s < times.Length; s++)
                {
                    SetTime(times[s]);
                    for (int f = 0; f < 6; f++) Render(camera);
                    var w = AgesVolumetricsWorld.Existing;
                    if (w != null) Debug.Log($"AGES-INFO reload world: drawn {w.LastOutput.instance_count}, waiting {w.LastOutput.waiting_count}, culled {w.LastOutput.culled_count}");
                    File.WriteAllBytes($"{output}/after_{s}.png", _pixels.EncodeToPNG());
                    var now = _pixels.GetRawTextureData<byte>().ToArray();
                    double sum = 0; int max = 0;
                    for (int i = 0; i < now.Length; i++) { int d = Math.Abs(now[i] - first[s][i]); sum += d; if (d > max) max = d; }
                    double mean = sum / now.Length;
                    Debug.Log($"AGES-INFO still {s}: mean abs difference {mean:0.0000} of 255, max {max}");
                    Check($"volume.scene_still_{s}_matches", mean < 0.5, $"mean {mean:0.0000}, max {max}");
                }
            }
            catch (Exception e) { Check("volume.scene_check", false, e.ToString()); }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            Debug.Log($"AGES-DONE volume scene check | {_failures} failures");
            if (Environment.GetEnvironmentVariable("AGES_CHAIN") != "1") EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        static Camera Scene()
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.30f, 0.34f, 0.42f);
            RenderSettings.skybox = null;

            // The animated density, 64^3 at 10 cm: a 6.4 m cube per puff.
            _before = Cook(128, 6.4f / 128f, 2, AnimFrames, OldRate, "Smoke128x24");
            var asset = _after = Cook(128, 6.4f / 128f, 3, NewFrames, NewFrames / 3f, "Smoke128x72");

            var ground = GameObject.CreatePrimitive(PrimitiveType.Cube);
            ground.transform.position = new Vector3(0f, -0.5f, 0f);
            ground.transform.localScale = new Vector3(40f, 1f, 30f);
            ground.GetComponent<Renderer>().sharedMaterial = Lit("Ground", new Color(0.42f, 0.40f, 0.36f), 0.1f);
            var stone = Lit("Stone", new Color(0.75f, 0.74f, 0.72f), 0.2f);
            for (int i = 0; i < 6; i++)
            {
                var pillar = GameObject.CreatePrimitive(i % 2 == 0 ? PrimitiveType.Cube : PrimitiveType.Cylinder);
                pillar.transform.position = new Vector3(-9f + i * 3.6f, 1.2f, 3.5f + (i % 3) * 1.5f);
                pillar.transform.localScale = new Vector3(1f, 1.2f + 0.3f * (i % 3), 1f);
                pillar.GetComponent<Renderer>().sharedMaterial = stone;
            }

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(32f, -35f, 0f);
            sun.intensity = 4.5f;
            sun.color = new Color(1f, 0.94f, 0.85f);
            sun.shadows = LightShadows.Soft;

            _volumes = new[]
            {
                Puff(asset, "Smoke centre", new Vector3(0f, 0f, 0f), new Color(1f, 1f, 1f), 3.5f, 0f, 0f),
                Puff(asset, "Smoke left, thin", new Vector3(-6f, 0f, 0.5f), new Color(0.85f, 0.88f, 1f), 1.6f, 0f, 9f),
                Puff(asset, "Smoke right, warm", new Vector3(6f, 0f, 0.5f), new Color(1f, 0.78f, 0.55f), 3f, 0f, 17f),
            };
            _offsets = _volumes.Select(v => v.frame).ToArray();

            var cameraObject = new GameObject("Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0f, 2.6f, -11.5f);
            camera.transform.LookAt(new Vector3(0f, 3.0f, 0f));
            camera.fieldOfView = 48f;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 120f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.45f, 0.6f, 0.8f);
            camera.allowHDR = true;
            var extra = camera.GetUniversalAdditionalCameraData();
            extra.renderPostProcessing = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;
            _camBase = camera.transform.position;
            // The scene stores the recipe, not the 55 MB of cooked density: each volume regenerates it at load.
            foreach (var v in _volumes) v.gameObject.AddComponent<AgesVolumeDemoSmoke>();
            foreach (var v in _volumes) v.asset = null;
            EditorSceneManager.SaveScene(scene, Folder + "VolumeDemo.unity");
            foreach (var v in _volumes) v.asset = asset;
            return camera;
        }

        static void SetTime(float seconds)
        {
            float scale = _rate / OldRate; // offsets are in keyframes of the 24-keyframe loop
            for (int i = 0; i < _volumes.Length; i++) _volumes[i].frame = (_offsets[i] + seconds * OldRate) * scale;
        }

        static RenderTexture _target;
        static Texture2D _pixels, _one;

        static void Render(Camera camera)
        {
            RenderPipeline.SubmitRenderRequest(camera, new RenderPipeline.StandardRequest { destination = _target });
            RenderTexture.active = _target;
            _one.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
        }

        // Mean of the red/green/blue bytes over the picture.
        static double Mean(Texture2D t)
        {
            var raw = t.GetRawTextureData<byte>();
            double sum = 0;
            for (int i = 0; i < raw.Length; i += 7) sum += raw[i];
            return sum / (raw.Length / 7);
        }

        static int _waitingMax;

        struct Metrics { public double rough, flicker, temporal, edges, cost, frame; public int drawn; }

        // before: 24 keyframes per second-of-3 (8 per second), fixed jitter, no accumulation.
        // after: 72 keyframes (24 per second), jitter moving each frame with the temporal accumulation, raised streaming budget.
        static void Configure(AgesVolumetricsFeature feature, bool after, bool? temporal = null)
        {
            var asset = after ? _after : _before;
            foreach (var v in _volumes) v.asset = asset;
            feature.softenComposite = false;
            feature.antiAlias = true;
            feature.temporalAccumulation = temporal ?? after;
            feature.streamingBudgetScale = after ? 4f : 1f;
            _rate = asset.FrameCount / 3f;
        }

        static float[] Gray()
        {
            var raw = _pixels.GetRawTextureData<byte>();
            var g = new float[Width * Height];
            for (int i = 0; i < g.Length; i++) g[i] = raw[i * 3 + 1];
            return g;
        }

        const int RX0 = 250, RX1 = 1650, RY0 = 150, RY1 = 750;

        // Mean absolute second difference in x and y: pixel-scale noise and stair-stepping.
        static double Roughness(float[] g)
        {
            double sum = 0; long n = 0;
            for (int y = RY0; y < RY1; y++)
                for (int x = RX0; x < RX1; x++)
                {
                    int i = y * Width + x;
                    sum += Math.Abs(g[i - 1] - 2f * g[i] + g[i + 1]) + Math.Abs(g[i - Width] - 2f * g[i] + g[i + Width]);
                    n++;
                }
            return sum / n;
        }

        static double MeanDiff(float[] a, float[] b, float[] c = null)
        {
            double sum = 0; long n = 0;
            for (int y = RY0; y < RY1; y++)
                for (int x = RX0; x < RX1; x++)
                {
                    int i = y * Width + x;
                    sum += c == null ? Math.Abs(a[i] - b[i]) : Math.Abs(a[i] - 2f * b[i] + c[i]);
                    n++;
                }
            return sum / n;
        }

        static Metrics Measure(Camera camera, AgesVolumetricsFeature feature, string stillPath)
        {
            var m = new Metrics();
            SetTime(6f);
            for (int i = 0; i < 48; i++) Render(camera);
            m.drawn = world0();
            var a = Gray();
            Render(camera);
            var b = Gray();
            m.flicker = MeanDiff(a, b);        // same time, same camera: only the sampling pattern differs
            m.rough = Roughness(b);
            m.edges = Edges();
            File.WriteAllBytes(stillPath, _pixels.EncodeToPNG());
            var t = new float[3][];
            for (int k = 0; k < 3; k++)
            {
                SetTime(6f + k / (float)Fps);
                for (int r = 0; r < 4; r++) Render(camera);
                t[k] = Gray();
                _waitingMax = Math.Max(_waitingMax, (int)AgesVolumetricsWorld.Existing.LastOutput.waiting_count);
            }
            m.temporal = MeanDiff(t[0], t[1], t[2]); // smooth motion has a small second difference over time
            SetTime(6f);
            for (int i = 0; i < 12; i++) Render(camera);
            m.cost = Bench(camera, feature, out m.frame);
            return m;
        }

        struct Moving { public double noise, chop, mean, sharp; public int waiting; }

        static float[] Region()
        {
            var raw = _pixels.GetRawTextureData<byte>();
            int w = RX1 - RX0, h = RY1 - RY0;
            var g = new float[w * h];
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) g[y * w + x] = raw[((y + RY0) * Width + x + RX0) * 3 + 1];
            return g;
        }

        // Smoke interior: pixels whose whole 3x3 neighbourhood is neither sky nor a bright pillar, above the horizon.
        // Geometry edges and the smoke silhouette are left out, so camera motion does not count as noise.
        static bool[] Interior(float[] g, int w, int h)
        {
            float sky = g[0];
            var ok = new bool[w * h];
            for (int y = 1; y < h - 1 && y < 520; y++)
                for (int x = 1; x < w - 1; x++)
                {
                    bool all = true;
                    for (int dy = -1; dy <= 1 && all; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            float v = g[(y + dy) * w + x + dx];
                            if (Math.Abs(v - sky) < 12f || v > 235f) { all = false; break; }
                        }
                    ok[y * w + x] = all;
                }
            return ok;
        }

        // Moves the camera along a slow path while the smoke animates. Noise: what is left of the frame-to-frame
        // difference inside the smoke after removing its local 3x3 mean (smooth motion has a smooth difference, grain
        // and boiling detail do not). Choppiness: spread of the size of the per-frame change (smooth motion changes by
        // about the same amount every frame).
        static Moving MeasureMoving(Camera camera, AgesVolumetricsFeature feature, bool after, bool? temporal = null)
        {
            Configure(feature, after, temporal);
            const float t0 = 6f;
            MoveCamera(camera, t0); SetTime(t0);
            for (int i = 0; i < 40; i++) Render(camera);
            var prev = Region();
            int w = RX1 - RX0, h = RY1 - RY0;
            var d = new float[w * h];
            var m = new List<double>();
            double noise = 0, sharp = 0; int waiting = 0;
            for (int k = 1; k <= 60; k++)
            {
                float t = t0 + k / (float)Fps;
                MoveCamera(camera, t); SetTime(t);
                Render(camera);
                if (AgesVolumetricsWorld.Existing.LastOutput.waiting_count > 0) waiting++;
                sharp += Edges();
                var cur = Region();
                var inside = Interior(cur, w, h);
                double abs = 0, r = 0; long n = 0;
                for (int i = 0; i < d.Length; i++) d[i] = cur[i] - prev[i];
                for (int y = 1; y < h - 1; y++)
                    for (int x = 1; x < w - 1; x++)
                    {
                        int i = y * w + x;
                        if (!inside[i]) continue;
                        float avg = (d[i - w - 1] + d[i - w] + d[i - w + 1] + d[i - 1] + d[i] + d[i + 1] + d[i + w - 1] + d[i + w] + d[i + w + 1]) / 9f;
                        r += Math.Abs(d[i] - avg);
                        abs += Math.Abs(d[i]);
                        n++;
                    }
                m.Add(n > 0 ? abs / n : 0);
                noise += n > 0 ? r / n : 0;
                prev = cur;
            }
            double mean = m.Average();
            double var = m.Select(x => (x - mean) * (x - mean)).Average();
            camera.transform.position = _camBase;
            camera.transform.LookAt(new Vector3(0f, 3.0f, 0f));
            return new Moving { noise = noise / 60.0, chop = Math.Sqrt(var) / Math.Max(mean, 1e-6), mean = mean, sharp = sharp / 60.0, waiting = waiting };
        }

        static void RecordCompare(Camera camera, AgesVolumetricsFeature feature, string output)
        {
            foreach (bool after in new[] { false, true })
            {
                var dir = output + (after ? "/cmp_new" : "/cmp_old");
                Directory.CreateDirectory(dir);
                Configure(feature, after);
                const float t0 = 2f;
                MoveCamera(camera, t0); SetTime(t0);
                for (int i = 0; i < 40; i++) Render(camera);
                for (int k = 0; k < 6 * Fps; k++)
                {
                    float t = t0 + k / (float)Fps;
                    MoveCamera(camera, t); SetTime(t);
                    Render(camera);
                    File.WriteAllBytes($"{dir}/frame_{k:D5}.png", _pixels.EncodeToPNG());
                }
            }
            Configure(feature, true);
            camera.transform.position = _camBase;
            camera.transform.LookAt(new Vector3(0f, 3.0f, 0f));
        }

        static int world0() => AgesVolumetricsWorld.Existing != null ? (int)AgesVolumetricsWorld.Existing.LastOutput.instance_count : 0;

        static double Median(List<double> v) { v.Sort(); return v[v.Count / 2]; }

        // GPU-synchronised frame time (one pixel is read back each render) with the feature on minus off.
        static double Bench(Camera camera, AgesVolumetricsFeature feature, out double fullFrame)
        {
            var on = new List<double>(); var off = new List<double>();
            var sw = new Stopwatch();
            for (int round = 0; round < 20; round++)
                foreach (bool active in new[] { true, false })
                {
                    feature.SetActive(active);
                    sw.Restart();
                    RenderPipeline.SubmitRenderRequest(camera, new RenderPipeline.StandardRequest { destination = _target });
                    RenderTexture.active = _target;
                    _one.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
                    RenderTexture.active = null;
                    (active ? on : off).Add(sw.Elapsed.TotalMilliseconds);
                }
            feature.SetActive(true);
            Render(camera);
            fullFrame = Median(on);
            return Median(on) - Median(off);
        }

        // Sum of horizontal red-channel gradients: higher means crisper detail.
        static double Edges()
        {
            var raw = _pixels.GetRawTextureData<byte>();
            double sum = 0;
            for (int y = 150; y < 750; y += 2)
                for (int x = 250; x < 1650; x++)
                {
                    int i = (y * Width + x) * 3;
                    sum += Math.Abs(raw[i] - raw[i + 3]);
                }
            return sum / (600 * 1400 / 2.0);
        }

        static void Record()
        {
            var feature = Pipeline(out var asset);
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
            var camera = Scene();
            var output = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/VolumeDemo");
            if (Directory.Exists(output)) Directory.Delete(output, true);
            Directory.CreateDirectory(output + "/stills");
            Directory.CreateDirectory(output + "/video");

            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            _one = new Texture2D(1, 1, TextureFormat.RGB24, false);
            Debug.Log($"AGES-INFO gpu {SystemInfo.graphicsDeviceName} {SystemInfo.graphicsDeviceType}");

            // Before: the anti-aliased demo as approved for look (24 keyframes, fixed jitter, no accumulation).
            Configure(feature, false);
            var before = Measure(camera, feature, output + "/before_6.png");
            // After: temporal accumulation, 72 keyframes.
            Configure(feature, true);
            var after = Measure(camera, feature, output + "/after_6.png");
            Check("volume.before_after_drawn", before.drawn >= 3 && after.drawn >= 3, $"{before.drawn} and {after.drawn} drawn");
            Debug.Log($"AGES-INFO aliasing metrics (smoke region, green channel, 0-255): " +
                $"pixel roughness before {before.rough:0.000} after {after.rough:0.000}; " +
                $"static flicker before {before.flicker:0.000} after {after.flicker:0.000}; " +
                $"temporal second difference before {before.temporal:0.000} after {after.temporal:0.000}; " +
                $"edge energy before {before.edges:0.000} after {after.edges:0.000}");
            Debug.Log($"AGES-INFO gpu volume cost at 1080p (frame ms on minus off, median of 20): before {before.cost:0.0}, after {after.cost:0.0}; full frame before {before.frame:0.0}, after {after.frame:0.0}");
            var mb = MeasureMoving(camera, feature, false);
            var ma = MeasureMoving(camera, feature, true);
            var mm = MeasureMoving(camera, feature, true, false);
            Debug.Log($"AGES-INFO moving, 72 keyframes without accumulation: noise {mm.noise:0.000}, choppiness {mm.chop:0.000}, edge energy {mm.sharp:0.000}; so accumulation alone changes noise {mm.noise:0.000} -> {ma.noise:0.000}");
            Debug.Log($"AGES-INFO moving camera, smoke region: frame-to-frame noise energy before {mb.noise:0.000} after {ma.noise:0.000}; " +
                $"choppiness (std/mean of per-frame change) before {mb.chop:0.000} after {ma.chop:0.000}; mean per-frame change before {mb.mean:0.000} after {ma.mean:0.000}; edge energy {mb.sharp:0.000} and {ma.sharp:0.000}; waiting frames {mb.waiting} and {ma.waiting}");
            Check("volume.noise_down_moving", ma.noise <= mb.noise * 0.85, $"{mb.noise:0.000} -> {ma.noise:0.000}");
            Check("volume.choppiness_down", ma.chop <= mb.chop * 0.9, $"{mb.chop:0.000} -> {ma.chop:0.000}");
            Check("volume.moving_still_sharp", ma.sharp >= mb.sharp * 0.9, $"edge energy while moving {mb.sharp:0.000} -> {ma.sharp:0.000}");
            Check("volume.moving_no_waiting", ma.waiting == 0, $"{ma.waiting} waiting frames with the new setup");
            Configure(feature, true);
            Check("volume.still_sharp", after.edges >= before.edges * 0.9, $"edge energy {before.edges:0.000} -> {after.edges:0.000}");

            SetTime(0f);
            for (int i = 0; i < 40; i++) Render(camera);   // let streaming make the tiles resident
            double on = Mean(_pixels);
            File.WriteAllBytes(output + "/check_on.png", _pixels.EncodeToPNG());
            var world = AgesVolumetricsWorld.Existing;
            AgesVolumeStats stats = default;
            bool haveStats = world != null && world.TryGetStats(out stats);
            Check("volume.world_ran", haveStats && stats.instances >= 3,
                haveStats ? $"{stats.instances} instances, {stats.resident_tiles} resident tiles, {stats.pending_requests} pending, drawn {world.LastOutput.instance_count}, culled {world.LastOutput.culled_count}, waiting {world.LastOutput.waiting_count}" : "no world");
            Check("volume.drawn", haveStats && world.LastOutput.instance_count >= 3, haveStats ? $"{world.LastOutput.instance_count} drawn" : "none");

            feature.SetActive(false);
            for (int i = 0; i < 3; i++) Render(camera);
            double off = Mean(_pixels);
            File.WriteAllBytes(output + "/check_off.png", _pixels.EncodeToPNG());
            feature.SetActive(true);
            Check("volume.changes_the_picture", Math.Abs(on - off) > 1.0, $"mean {off:0.00} feature off, {on:0.00} on");

            if (world == null || world.LastOutput.instance_count < 3) return; // nothing to film

            float[] stillTimes = { 0f, 3f, 6f, 10f, 14f, 18f };
            for (int i = 0; i < stillTimes.Length; i++)
            {
                SetTime(stillTimes[i]);
                for (int f = 0; f < 3; f++) Render(camera);
                File.WriteAllBytes($"{output}/stills/still_{i}.png", _pixels.EncodeToPNG());
            }

            Configure(feature, true);
            SetTime(0f);
            for (int i = 0; i < 40; i++) Render(camera);
            int waitingFrames = 0;
            var simFrames = new List<float>();
            var thumbs = new List<float[]>();
            var sw = Stopwatch.StartNew();
            var times = new List<double>();
            for (int f = 0; f < Fps * Seconds; f++)
            {
                SetTime(f / (float)Fps);
                simFrames.Add(_volumes[0].frame);
                sw.Restart();
                Render(camera);
                times.Add(sw.Elapsed.TotalMilliseconds);
                if (AgesVolumetricsWorld.Existing.LastOutput.waiting_count > 0) waitingFrames++;
                File.WriteAllBytes($"{output}/video/frame_{f:D5}.png", _pixels.EncodeToPNG());
                var thumb = new float[(RX1 - RX0) / 8 * ((RY1 - RY0) / 8)];
                var raw = _pixels.GetRawTextureData<byte>();
                for (int ty = 0, ti = 0; ty < (RY1 - RY0) / 8; ty++)
                    for (int tx = 0; tx < (RX1 - RX0) / 8; tx++) thumb[ti++] = raw[((RY0 + ty * 8) * Width + RX0 + tx * 8) * 3 + 1];
                thumbs.Add(thumb);
            }
            // Pacing: every frame advances the simulated time by the same step, and no frame repeats or jumps.
            double step = simFrames[1] - simFrames[0], worstStep = 0;
            for (int f = 1; f < simFrames.Count; f++) worstStep = Math.Max(worstStep, Math.Abs(simFrames[f] - simFrames[f - 1] - step));
            var change = new List<double>();
            for (int f = 1; f < thumbs.Count; f++)
            {
                double sum = 0;
                for (int i = 0; i < thumbs[f].Length; i++) sum += Math.Abs(thumbs[f][i] - thumbs[f - 1][i]);
                change.Add(sum / thumbs[f].Length);
            }
            var med = change.OrderBy(c => c).ToArray()[change.Count / 2];
            int repeated = change.Count(c => c < 1e-4), jumps = change.Count(c => c > 3.0 * med + 0.05);
            Check("volume.video_pacing", worstStep < 1e-3 && repeated == 0 && jumps == 0,
                $"keyframe step {step:0.0000} per frame (worst deviation {worstStep:0.00000}), {repeated} repeated frames, {jumps} jumps, median change {med:0.000}");
            File.WriteAllLines(output + "/times.txt", times.Select(t => t.ToString("0.00", CultureInfo.InvariantCulture)));
            var sorted = times.OrderBy(t => t).ToArray();
            RecordCompare(camera, feature, output);
            Check("volume.no_waiting_frames", waitingFrames == 0, $"{waitingFrames} of {Fps * Seconds} video frames had an instance waiting on tiles");
            Check("volume.video_frames", sorted.Length == Fps * Seconds,
                $"{sorted.Length} frames, render ms median {sorted[sorted.Length / 2]:0.0}, 95th {sorted[sorted.Length * 95 / 100]:0.0}");
        }
    }
}
