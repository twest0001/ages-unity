// Batch-mode validator (needs graphics):  -executeMethod VirtualGeometry.Raster.VGRasterValidation.Run   (without -quit)
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Raster
{
    public static class VGRasterValidation
    {
        const string Folder = "Assets/VGSamples/TestScene";
        const string ScenePath = Folder + "/VGTestScene.unity";
        static int s_Failures, s_Errors;

        public static void Run()
        {
            Application.logMessageReceived += OnLog;
            ShaderUtil.allowAsyncCompilation = false; // captures must never show placeholder shaders
            try
            {
                if (!Spike()) { Finish(); return; }
                StubChecks();
                EnsureTestScene();
                StartPlayTest();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Failures++;
                Finish();
            }
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (stack.Contains("UnityEditor.Search")) return; // editor indexing noise in batch mode
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert)
                if (!message.StartsWith("VG-FAIL")) s_Errors++;
        }

        static void Check(bool ok, string text)
        {
            if (ok) Debug.Log("VG-PASS " + text);
            else { s_Failures++; Debug.LogError("VG-FAIL " + text); }
        }

        static void Finish()
        {
            Debug.Log($"VG-RESULT failures={s_Failures}");
            VirtualGeometry.EditorTools.VGValidationExit.Exit("VGRasterValidation", s_Failures == 0 ? 0 : 1);
        }

        static bool Spike()
        {
            var cs = Resources.Load<ComputeShader>("VirtualGeometry/Raster/VGSpike");
            int k = cs.FindKernel("Spike");
            if (!cs.IsSupported(k)) { Check(false, "spike: kernel not supported"); return false; }
            using var buf = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 2, 4);
            buf.SetData(new uint[2]);
            cs.SetVector("_VGViewport", new Vector4(1, 1, 1, 1));
            cs.SetBuffer(k, "_VGVisBuffer", buf);
            cs.Dispatch(k, 1, 1, 1);
            var d = new uint[2];
            buf.GetData(d);
            bool ok = d[0] == 63u && d[1] == 0x3F000000u;
            Check(ok, $"spike: {SystemInfo.graphicsDeviceType} {SystemInfo.graphicsDeviceName} IsSupported=True id={d[0]} depthBits=0x{d[1]:X8}");
            return ok;
        }

        static VGSettings Settings() =>
            AssetDatabase.LoadAssetAtPath<ScriptableRendererData>("Assets/Settings/VG_URP_Renderer.asset")
                .rendererFeatures.OfType<VirtualGeometryRendererFeature>().First().settings;

        static Color[] Render(Camera camera, RenderTexture rt)
        {
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var request = AsyncGPUReadback.Request(rt, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            return request.GetData<Color>().ToArray();
        }

        // Pixels come from an sRGB (or float) target read back as float; PNGs are written from a fresh sRGB render.
        static void Save(Camera camera, int width, int height, string name)
        {
            var rt = new RenderTexture(width, height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = rt });
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(width, height, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, width, height), 0, 0);
            RenderTexture.active = previous;
            Directory.CreateDirectory(Folder + "/Captures");
            File.WriteAllBytes($"{Folder}/Captures/{name}.png", tex.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(tex);
            rt.Release();
        }

        static float Fraction(int n, int total) => n / (float)Mathf.Max(1, total);

        static (Camera, Light) CameraAndLight()
        {
            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 600f;
            camera.fieldOfView = 55f;
            var light = new GameObject("Sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.Soft;
            light.intensity = 1.2f;
            light.color = new Color(1f, 0.96f, 0.9f);
            light.transform.rotation = Quaternion.Euler(42f, -35f, 0f);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.35f, 0.38f, 0.45f);
            DynamicGI.UpdateEnvironment();
            return (camera, light);
        }

        static void StubChecks()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var (camera, _) = CameraAndLight();
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.transform.position = new Vector3(6f, 11f, -22f);
            camera.transform.LookAt(new Vector3(0f, 0f, -2f));

            var asset = VGStubMeshFactory.CreateTerrainDag(5, 32f, 2f);
            var material = VGMaterial.Default;
            material.baseColor = VGMaterial.ShaderColor(new Color(0.6f, 0.55f, 0.45f));
            material.smoothness = 0.3f;

            var terrain = new GameObject("reference terrain");
            terrain.AddComponent<MeshFilter>().sharedMesh = VGDenseMeshes.FromDagLevel(asset, 0);
            var reference = terrain.AddComponent<MeshRenderer>();
            var lit = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            lit.SetColor("_BaseColor", new Color(0.6f, 0.55f, 0.45f));
            lit.SetFloat("_Smoothness", 0.3f);
            reference.sharedMaterial = lit;
            reference.shadowCastingMode = ShadowCastingMode.Off;

            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            cube.transform.localScale = new Vector3(7f, 2.4f, 7f);
            var magenta = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            magenta.SetColor("_BaseColor", Color.magenta);
            cube.GetComponent<MeshRenderer>().sharedMaterial = magenta;

            var quad = GameObject.CreatePrimitive(PrimitiveType.Quad);
            quad.transform.SetParent(camera.transform, false);
            quad.transform.localPosition = new Vector3(0, 0, 1f);
            quad.transform.localScale = new Vector3(4f, 3f, 1f);
            quad.GetComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Hidden/VGSamples/ShowSceneDepth"));
            quad.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
            quad.SetActive(false);

            const int w = 1280, h = 720;
            var rt = new RenderTexture(w, h, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            var settings = Settings();
            float threshold = settings.lodThresholdPx;
            bool forceStub = settings.forceStubCulling;
            settings.forceStubCulling = true; // VGStubCulling.Split only affects the stub culler; the GPU culler splits by screen size
            var split = VGStubCulling.Split;
            settings.lodThresholdPx = 0f; // LOD 0 cut: identical geometry to the reference mesh, no stub T-junctions
            VGStubCulling.Split = VGStubRasterSplit.Alternate;
            int handle = VGScene.AddInstance(asset, Matrix4x4.identity, new[] { material });

            Color[] Shot(bool vg, bool depth = false)
            {
                VGScene.Enabled = vg;
                reference.enabled = !vg;
                quad.SetActive(depth);
                return Render(camera, rt);
            }

            Shot(true); Shot(false); Shot(true, true); // warm-up (shader variants)
            Color[] a = Shot(true), b = Shot(false);
            Save(camera, w, h, "stub_reference");
            VGScene.Enabled = true; reference.enabled = false;
            Save(camera, w, h, "stub_vg");

            bool Magenta(Color c) => c.r > 0.8f && c.g < 0.1f && c.b > 0.8f;
            int either = 0, differ = 0, cubeVg = 0, bad = 0;
            double sum = 0;
            for (int i = 0; i < a.Length; i++)
            {
                bool ma = Magenta(a[i]), mb = Magenta(b[i]);
                if (ma) cubeVg++;
                if (ma || mb) either++;
                if (ma != mb) differ++;
                float d = Mathf.Max(Mathf.Abs(a[i].r - b[i].r), Mathf.Abs(a[i].g - b[i].g), Mathf.Abs(a[i].b - b[i].b));
                sum += d;
                if (d > 0.03f) bad++;
            }
            reference.enabled = false; VGScene.Enabled = false;
            int cubeAlone = Render(camera, rt).Count(Magenta);
            Check(cubeVg > 1000 && cubeVg < cubeAlone * 0.97f && Fraction(differ, either) < 0.01f,
                $"depth integration: cube visible {cubeVg} px of {cubeAlone} without terrain; mask differs from ordinary-mesh render on {differ} px ({Fraction(differ, either):P3})");
            Check(sum / a.Length < 0.01 && Fraction(bad, a.Length) < 0.02f,
                $"lit resolve vs URP Lit: mean max-channel difference {sum / a.Length:F5} (linear), {Fraction(bad, a.Length):P3} of pixels differ by > 0.03");

            Color[] da = Shot(true, true), db = Shot(false, true);
            int depthBad = 0, depthCovered = 0;
            for (int i = 0; i < da.Length; i++)
            {
                if (da[i].r > 0f) depthCovered++;
                if (Mathf.Abs(da[i].r - db[i].r) > 1e-4f) depthBad++;
            }
            Check(depthCovered > a.Length / 4 && Fraction(depthBad, da.Length) < 0.005f,
                $"_CameraDepthTexture holds VG depth: {depthCovered} px non-zero, {depthBad} px differ from ordinary-mesh depth");
            quad.SetActive(false);

            // SW / HW agreement.
            reference.enabled = false; VGScene.Enabled = true;
            uint[] Vis(VGStubRasterSplit s)
            {
                VGStubCulling.Split = s;
                Render(camera, rt);
                var data = new uint[w * h * 2];
                VGGpuRaster.LastVisBuffer.GetData(data);
                return data;
            }
            uint[] sw = Vis(VGStubRasterSplit.AllSoftware), hw = Vis(VGStubRasterSplit.AllHardware), alt = Vis(VGStubRasterSplit.Alternate);
            int covered = 0, within1 = 0, within4 = 0, within16 = 0, coverage = 0, holes = 0, swCovered = 0;
            float maxRelative = 0f;
            for (int i = 0; i < w * h; i++)
            {
                uint x = sw[i * 2 + 1], y = hw[i * 2 + 1], z = alt[i * 2 + 1];
                if (x != 0) swCovered++;
                if (y != 0) covered++;
                if ((x == 0) != (y == 0)) coverage++;
                if (y != 0 && z == 0) holes++;
                long ulp = (x == 0) != (y == 0) ? long.MaxValue : Math.Abs((long)x - y);
                if (ulp <= 1) within1++;
                if (ulp <= 4) within4++;
                if (ulp <= 16) within16++;
                if (x != 0 && y != 0) maxRelative = Mathf.Max(maxRelative, Mathf.Abs(BitConverter.Int32BitsToSingle((int)x) / BitConverter.Int32BitsToSingle((int)y) - 1f));
            }
            Debug.Log($"VG sw/hw: swCovered={swCovered} hwCovered={covered} coverageMismatch={coverage} depth within 1/4/16 ULP: {Fraction(within1, w * h):P4} / {Fraction(within4, w * h):P4} / {Fraction(within16, w * h):P4}, max relative difference {maxRelative:E2}");
            // Tolerance is relative (DESIGN.md section 2): identical coverage, depth within 1e-3 relative. The HW path's
            // depth interpolation is less precise than the SW path's, so exact-ULP agreement is not expected.
            Check(covered > w * h / 4 && coverage == 0 && maxRelative <= 1e-3f,
                $"SW/HW agreement: coverage mismatch {coverage} px, max relative depth difference {maxRelative:E2} (limit 1e-3); {Fraction(within4, w * h):P4} within 4 ULP");
            Check(covered > 0 && Fraction(holes, covered) < 0.0001f, $"Alternate split: {holes} holes against all-HW coverage of {covered} px");

            VGStubCulling.Split = VGStubRasterSplit.Alternate;
            settings.debugView = VGDebugView.RasterPath;
            Save(camera, w, h, "stub_rasterpath");
            settings.debugView = VGDebugView.Clusters;
            Save(camera, w, h, "stub_clusters");
            foreach (var view in new[] { VGDebugView.Triangles, VGDebugView.LodLevel, VGDebugView.Depth })
            {
                settings.debugView = view;
                Render(camera, rt);
            }

            settings.debugView = VGDebugView.None;
            settings.lodThresholdPx = threshold;
            settings.forceStubCulling = forceStub;
            VGStubCulling.Split = split;
            VGScene.RemoveInstance(handle);
            VGScene.Enabled = true;
            rt.Release();
        }

        static void EnsureTestScene()
        {
            if (File.Exists(ScenePath)) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var (camera, _) = CameraAndLight();
            camera.transform.position = new Vector3(0f, 14f, -140f);
            camera.transform.rotation = Quaternion.Euler(14f, 0f, 0f);
            new GameObject("VG test scene").AddComponent<VGTestScene>();
            EditorSceneManager.SaveScene(scene, ScenePath);
        }

        // ---- Play mode ----
        const int W = 1920, H = 1080;
        static int s_LastFrame, s_Frames, s_ErrorsAtStart;
        static readonly List<string> s_Timings = new List<string>();
        static RenderTexture s_Target;
        static bool s_OptionsEnabled;
        static EnterPlayModeOptions s_Options;
        static readonly Stopwatch s_Watchdog = new Stopwatch();

        // GPU timestamps through Unity's profiler Recorders (per RenderGraph pass name; camera sampler for the whole frame).
        static readonly string[] s_Markers =
        {
            "UniversalRenderPipeline.RenderSingleCameraInternal: Main Camera",
            "VG Clear", "VG Cull Main", "VG Raster SW Main", "VG Raster HW Main", "VG HZB Main",
            "VG Cull Post", "VG Raster SW Post", "VG Raster HW Post", "VG HZB Post", "VG Resolve",
        };
        static readonly Dictionary<string, UnityEngine.Profiling.Recorder> s_Recorders = new Dictionary<string, UnityEngine.Profiling.Recorder>();
        static readonly Dictionary<string, (double gpu, double cpu, int n)> s_Acc = new Dictionary<string, (double, double, int)>();

        static void SampleRecorders()
        {
            if (s_Recorders.Count == 0)
                foreach (var m in s_Markers)
                {
                    var r = UnityEngine.Profiling.Recorder.Get(m);
                    if (r.isValid) { r.enabled = true; s_Recorders[m] = r; }
                }
            foreach (var kv in s_Recorders)
            {
                s_Acc.TryGetValue(kv.Key, out var a);
                long g = kv.Value.gpuElapsedNanoseconds, c = kv.Value.elapsedNanoseconds;
                if (g > 0 || c > 0) s_Acc[kv.Key] = (a.gpu + g * 1e-6, a.cpu + c * 1e-6, a.n + 1);
            }
        }

        static void FlushRecorders(string label)
        {
            double vgGpu = 0;
            foreach (var m in s_Markers)
            {
                if (!s_Acc.TryGetValue(m, out var a) || a.n == 0) continue;
                if (m.StartsWith("VG ")) vgGpu += a.gpu / a.n;
                s_Timings.Add($"gpu-timestamps {label} '{m}': gpu {a.gpu / a.n:F3} ms, cpu {a.cpu / a.n:F3} ms (avg of {a.n} frames)");
            }
            s_Timings.Add($"gpu-timestamps {label} all VG passes: {vgGpu:F3} ms; SystemInfo.supportsGpuRecorder={SystemInfo.supportsGpuRecorder}");
            s_Acc.Clear();
        }

        static void StartPlayTest()
        {
            EditorSceneManager.OpenScene(ScenePath);
            s_OptionsEnabled = EditorSettings.enterPlayModeOptionsEnabled;
            s_Options = EditorSettings.enterPlayModeOptions;
            EditorSettings.enterPlayModeOptionsEnabled = true;
            EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload;
            s_ErrorsAtStart = s_Errors;
            s_Watchdog.Start();
            EditorApplication.update += Tick;
            EditorApplication.EnterPlaymode();
        }

        static void Tick()
        {
            try
            {
                if (s_Watchdog.Elapsed.TotalMinutes > 4) { Check(false, $"play mode: timed out at frame {s_Frames}"); EndPlayTest(); return; }
                if (!EditorApplication.isPlaying) return;
                EditorApplication.QueuePlayerLoopUpdate();
                var scene = UnityEngine.Object.FindAnyObjectByType<VGTestScene>();
                if (scene == null || scene.InstanceCount == 0 || Time.frameCount == s_LastFrame) return;
                s_LastFrame = Time.frameCount;
                if (s_Target == null) s_Target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                Camera.main.targetTexture = s_Target;
                s_Frames++;

                if ((s_Frames >= 100 && s_Frames < 140) || (s_Frames >= 200 && s_Frames < 240)) SampleRecorders();
                if (s_Frames == 140) FlushRecorders("VG on");
                if (s_Frames == 240) FlushRecorders("VG off");
                if (s_Frames == 140 || s_Frames == 240)
                {
                    var s = VGGpuRaster.Stats;
                    s_Timings.Add($"play frame {s_Frames} VG={(VGScene.Enabled ? "on" : "off")}: FrameTimingManager cpu={scene.CpuMs:F1} ms gpu={scene.GpuMs:F1} ms, VG clusters sw={s.SwClusters} hw={s.HwClusters} tris sw={s.SwTriangles} hw={s.HwTriangles}");
                }
                if (s_Frames == 150) scene.SetVirtualGeometry(false);
                if (s_Frames == 250) scene.SetVirtualGeometry(true);
                if (s_Frames < 300) return;

                foreach (var t in s_Timings) Debug.Log("VG " + t);
                var stats = VGGpuRaster.Stats;
                Check(scene.InstanceCount >= 1000 && scene.UsingBuilder && scene.MaxSourceTriangles >= 1000000,
                    $"test scene: {scene.InstanceCount} VG instances, builder={(scene.UsingBuilder ? "yes" : "no (stub DAGs)")}, largest source mesh {scene.MaxSourceTriangles:N0} triangles, culling={(Settings().forceStubCulling ? "stub" : "GPU")}");
                Check(s_Errors == s_ErrorsAtStart && stats.SwTriangles + stats.HwTriangles > 0,
                    $"play mode: {s_Frames} frames with toggle off and on, {s_Errors - s_ErrorsAtStart} errors, {stats.SwTriangles + stats.HwTriangles} VG triangles rasterised");
                Measure(scene);
                EndPlayTest();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Failures++;
                EndPlayTest();
            }
        }

        static void Measure(VGTestScene scene)
        {
            var camera = Camera.main;
            camera.targetTexture = null;
            var images = new Color[2][];
            foreach (bool on in new[] { true, false })
            {
                scene.SetVirtualGeometry(on);
                var watch = new Stopwatch();
                var record = new Stopwatch();
                for (int i = -5; i < 30; i++)
                {
                    if (i == 0) { watch.Start(); record.Reset(); }
                    record.Start();
                    RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = s_Target });
                    record.Stop();
                    AsyncGPUReadback.Request(s_Target, 0, 0, 1, 0, 1, 0, 1).WaitForCompletion(); // one pixel: wait for the GPU
                }
                Debug.Log($"VG frame time {W}x{H} VG {(on ? "on " : "off")}: {watch.Elapsed.TotalMilliseconds / 30:F1} ms total (CPU record {record.Elapsed.TotalMilliseconds / 30:F1} ms, GPU wait {(watch.Elapsed - record.Elapsed).TotalMilliseconds / 30:F1} ms)");
                images[on ? 0 : 1] = Render(camera, s_Target);
                Save(camera, W, H, on ? "test_vg" : "test_ordinary");
            }
            double sum = 0;
            for (int i = 0; i < images[0].Length; i++)
                sum += Mathf.Abs(images[0][i].r - images[1][i].r) + Mathf.Abs(images[0][i].g - images[1][i].g) + Mathf.Abs(images[0][i].b - images[1][i].b);
            Debug.Log($"VG compare toggle: mean per-channel difference on vs off {sum / (3.0 * images[0].Length):F4}");
            scene.SetVirtualGeometry(true);
            var settings = Settings();
            foreach (var (view, name) in new[] { (VGDebugView.Clusters, "test_clusters"), (VGDebugView.RasterPath, "test_rasterpath"), (VGDebugView.LodLevel, "test_lodlevel") })
            {
                settings.debugView = view;
                Render(camera, s_Target); // warm-up
                Save(camera, W, H, name);
            }
            settings.debugView = VGDebugView.None;
        }

        static void EndPlayTest()
        {
            EditorApplication.update -= Tick;
            EditorSettings.enterPlayModeOptionsEnabled = s_OptionsEnabled;
            EditorSettings.enterPlayModeOptions = s_Options;
            AssetDatabase.SaveAssets();
            Finish();
        }
    }
}
