// Batch-mode check of virtual geometry at scale (needs graphics):
//   -executeMethod VirtualGeometry.Scale.VGScaleValidation.Run      this check only
//   -executeMethod VirtualGeometry.Scale.VGScaleValidation.RunAll   this check, then every VG validator, in one session (no -quit)
// Optional: VG_SCALE_REAL_VGEO = ';'-separated .vgeo paths whose LOD 0 is rebuilt with and without seam collapses.
//
// 1. Builder: meshes with normals and UVs split at every vertex (as the jungle exports are) must simplify to a root.
// 2. 5,000,001 instances: 4.75M behind the camera first, then 250k trees to the horizon and a terrain, so everything
//    visible has an instance index above the 4,194,240 that a 1D instance-cull dispatch can reach. The view is like the
//    showcase's canopy_horizon shot (110 m up, forest and terrain to the horizon).
// 3. Far field before (old builder, lists drop on overflow) and after (new builder, overflow handling), captured.
// 4. Stress: lists far too small for the view; growth to the budget, then coarser LOD and small-instance culling,
//    and the terrain stays complete.
// 5. Facing: one mesh with clusters on both rasterisers, seen from its front and its back, one-sided and two-sided
//    (VGMaterial.TwoSided), plus a mirrored instance; and the same rule in the shadow caster.
// 6. Alpha clip (VGMaterial.AlphaClip): the same mesh (every quad has 0..1 uv) with a base map whose left half is
//    transparent covers half the pixels on both rasterisers, front and two-sided back; a ramp map with cutoff 0.75 a
//    quarter; without the flag or without a base map all of them; and a clipped roof lets half the light through the
//    VG shadow caster.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using VirtualGeometry.Culling;
using VirtualGeometry.EditorTools;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Scale
{
    public static class VGScaleValidation
    {
        const int W = 1920, H = 1080;
        const int Filler = 4_750_000, Trees = 250_000;
        const int OneDimensionalLimit = 65535 * 64; // instances a 1D dispatch of 64-thread groups can cover
        // Test capacities are a quarter of the defaults (1M lists, 2M budget) to keep GPU frames short; the logic does not depend on size.
        const int TestCapacity = 1 << 18, TestBudget = 1 << 19, StressCapacity = 1 << 15, StressBudget = 1 << 16;
        // Private words of _VGCounters (VGCull.compute / VGCullingState).
        const int CntOccludedClusters = 10, CntBatchDrops = 11, CntSwDemand = 12, CntHwDemand = 13, CntPressure = 14, CntOverflowFrames = 15;
        const string OutFolder = "docs/vg-scale";

        static int s_Failures, s_DispatchErrors, s_OtherErrors, s_ListWarnings;
        /// <summary>Run only the facing and alpha-clip checks (6.), not the builder, real-mesh and 5M-instance parts.</summary>
        public static bool FacingOnly;
        static RenderTexture s_Target;

        static void Check(bool ok, string message)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "VG-PASS" : "VG-FAIL")} {message}");
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (message.Contains("Thread group count")) s_DispatchErrors++;
            else if (message.Contains("visible-cluster list")) s_ListWarnings++;
            else if ((type == LogType.Error || type == LogType.Exception || type == LogType.Assert)
                     && !message.StartsWith("VG-FAIL") && !stack.Contains("UnityEditor.Search")) s_OtherErrors++;
        }

        public static void Run()
        {
            s_Failures = s_DispatchErrors = s_OtherErrors = s_ListWarnings = 0;
            Application.logMessageReceived += OnLog;
            var watch = Stopwatch.StartNew();
            if (!ComputeShadersCompile())
            {
                // Nothing below can work; do not spend GPU time on it, and stop a chained run too.
                Debug.Log("VG-RESULT VGScaleValidation failures=1 (shaders do not compile; run aborted)");
                Application.logMessageReceived -= OnLog;
                EditorApplication.Exit(2);
                return;
            }
            try { Validate(); }
            catch (Exception e) { Debug.LogException(e); Check(false, "validator threw " + e.Message); }
            finally { Application.logMessageReceived -= OnLog; }
            Debug.Log($"VG-RESULT VGScaleValidation failures={s_Failures} ({watch.Elapsed.TotalSeconds:F0} s)");
            VGValidationExit.Exit("VGScaleValidation", s_Failures == 0 ? 0 : 1);
        }

        // ---------------------------------------------------------------- chain
        static readonly (string name, Action run)[] s_Chain =
        {
            ("VGScaleValidation", Run),
            ("VGBuilderValidation", () => { VGBuilderValidation.SkipLargeCuts = true; VGBuilderValidation.Run(); }),
            ("VGCullingValidation", Culling.VGCullingValidation.Run),
            ("VGSplitValidation", Raster.VGSplitValidation.Run),
            ("VGShadowValidation", Raster.VGShadowValidation.Run),
            ("VGMaterialValidation", Raster.VGMaterialValidation.Run),
            ("VGGpuTimingValidation", Diagnostics.VGGpuTimingValidation.Run),
            ("VGPerfBenchmark", Diagnostics.VGPerfBenchmark.Run),
            ("VGRasterValidation", Raster.VGRasterValidation.Run), // last: it ends inside Play mode
        };
        // What the material work touches (shaders of every raster path, builder, resolve), without the long scale run.
        static readonly (string name, Action run)[] s_MaterialChain =
        {
            ("VGMaterialValidation", Raster.VGMaterialValidation.Run),
            ("VGBuilderValidation", () => { VGBuilderValidation.SkipLargeCuts = true; VGBuilderValidation.Run(); }),
            ("VGSplitValidation", Raster.VGSplitValidation.Run),
            ("VGShadowValidation", Raster.VGShadowValidation.Run),
            ("VGScaleValidation", () => { FacingOnly = true; Run(); }), // facing and alpha clip on both rasterisers and shadows
            ("VGRasterValidation", Raster.VGRasterValidation.Run), // last: it ends inside Play mode
        };
        static (string name, Action run)[] s_Active = s_Chain;
        static int s_Next;
        static readonly List<string> s_Results = new List<string>();
        static bool s_AllPassed;

        public static void RunAll() => StartChain(s_Chain);

        /// <summary>-executeMethod VirtualGeometry.Scale.VGScaleValidation.RunMaterialChain: the shader compile gate, then the
        /// material, builder (quick), split, shadow and raster validators in one editor session.</summary>
        public static void RunMaterialChain()
        {
            s_Failures = 0;
            if (!ComputeShadersCompile())
            {
                Debug.Log("VG-CHAIN summary: shaders do not compile; run aborted");
                EditorApplication.Exit(2);
                return;
            }
            // VG_CHAIN_ONLY=name,name: run only those validators of the chain (after a fix to one of them).
            var only = Environment.GetEnvironmentVariable("VG_CHAIN_ONLY");
            var chain = string.IsNullOrEmpty(only) ? s_MaterialChain
                : s_MaterialChain.Where(c => only.Split(',').Contains(c.name)).ToArray();
            StartChain(chain);
        }

        static void StartChain((string name, Action run)[] chain)
        {
            s_Active = chain;
            s_Next = 0; s_Results.Clear(); s_AllPassed = true;
            VGValidationExit.Chain = OnValidatorDone;
            StartNext();
        }

        static void StartNext()
        {
            var (name, run) = s_Active[s_Next];
            Debug.Log($"VG-CHAIN start {name}");
            try { run(); }
            catch (Exception e) { Debug.LogException(e); OnValidatorDone(name, 1); }
        }

        static void OnValidatorDone(string name, int code)
        {
            if (s_Next >= s_Active.Length || s_Active[s_Next].name != name) return; // a late second report
            s_Results.Add($"{name} {(code == 0 ? "pass" : "FAIL")}");
            s_AllPassed &= code == 0;
            Debug.Log($"VG-CHAIN done {name}: exit {code}");
            if (++s_Next < s_Active.Length)
            {
                // Validators that build the test scene leave its instances registered (on their own they end the
                // process). Their in-memory meshes die with the next scene load, so start every validator empty.
                VGScene.RemoveAllInstances();
                VGScene.Enabled = true;
                EditorApplication.delayCall += StartNext;
                return;
            }
            Debug.Log($"VG-CHAIN summary: {string.Join(", ", s_Results)}");
            VGValidationExit.Chain = null;
            EditorApplication.Exit(s_AllPassed ? 0 : 1);
        }

        // Unity can import a broken compute shader without reporting it to scripts; compile each kernel for Vulkan
        // through the editor's per-kernel compiler and require bytecode.
        static bool ComputeShadersCompile()
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant", BindingFlags.Static | BindingFlags.NonPublic);
            if (compile == null) { Check(false, "ShaderUtil.CompileComputeShaderVariant is gone: no compute compile check"); return false; }
            bool all = true;
            foreach (var (path, kernels) in new[]
            {
                ("VirtualGeometry/Culling/VGCull", new[] { "Reset", "InstanceCullMain", "ResetPost", "InstanceCullPost", "PrepareClusterArgs", "ClusterCull", "OccludedClusterCull", "Finalize", "RewindPost" }),
                ("VirtualGeometry/Raster/VGRasterSW", new[] { "Clear", "RasterSW", "StatsArgs", "StatsHW" }),
                ("AgesVsm/AgesVsmClusterRaster", new[] { "Clear", "CullInstances", "CullClusters", "WriteArgs", "RasterClusters", "RasterTiles" }), // optional: AGES shadows' VG casters
            })
            {
                var cs = Resources.Load<ComputeShader>(path);
                if (cs == null && path.StartsWith("AgesVsm/")) { Debug.Log($"VG-INFO {path} not in this project: compile check skipped"); continue; }
                if (cs == null) { Check(false, $"{path} missing"); all = false; continue; }
                var failed = new List<string>();
                foreach (var k in kernels)
                {
                    int index = cs.HasKernel(k) ? cs.FindKernel(k) : -1;
                    if (index < 0) { failed.Add(k + " (no kernel)"); continue; }
                    var info = (ShaderData.VariantCompileInfo)compile.Invoke(null, new object[] { cs, index, new string[0], GraphicsDeviceType.Vulkan, BuildTarget.StandaloneLinux64 });
                    if (info.ShaderData == null || info.ShaderData.Length == 0)
                        failed.Add(k + ": " + string.Join(" | ", (info.Messages ?? new ShaderMessage[0]).Select(m => $"{m.message} ({m.file}:{m.line})")));
                }
                Check(failed.Count == 0, $"compute {path}: {kernels.Length - failed.Count}/{kernels.Length} kernels compile for Vulkan{(failed.Count > 0 ? ": " + string.Join("; ", failed) : "")}");
                all &= failed.Count == 0;
            }

            // The graphics passes that use VGCommon's facing rule (VGFacingCorner, in the vertex stage): compile that
            // stage for Vulkan. (This API returns no fragment bytecode for these passes, so the fragment stages are covered
            // by the import status here and by the raster validator's renders.)
            foreach (var name in new[] { "Hidden/VirtualGeometry/RasterHW", "Hidden/VirtualGeometry/ShadowCaster", "Hidden/VirtualGeometry/Resolve" })
            {
                var shader = Shader.Find(name);
                if (shader == null) { Check(false, $"{name} missing"); all = false; continue; }
                var info = ShaderUtil.GetShaderData(shader).GetSubshader(0).GetPass(0)
                    .CompileVariant(ShaderType.Vertex, new string[0], ShaderCompilerPlatform.Vulkan, BuildTarget.StandaloneLinux64);
                var messages = (info.Messages ?? new ShaderMessage[0]).Where(m => m.severity == ShaderCompilerMessageSeverity.Error).ToList();
                bool ok = info.ShaderData != null && info.ShaderData.Length > 0 && messages.Count == 0 && !ShaderUtil.ShaderHasError(shader);
                Check(ok, $"shader {name}: vertex stage compiles for Vulkan, import has no errors" +
                    (ok ? "" : ": " + string.Join(" | ", messages.Select(m => $"{m.message} ({m.file}:{m.line})")) + $" (import errors {ShaderUtil.ShaderHasError(shader)})"));
                all &= ok;
            }
            return all;
        }

        // ---------------------------------------------------------------- test
        struct Meshes { public VGMeshAsset tree, ground, rock; }

        static void Validate()
        {
            ShaderUtil.allowAsyncCompilation = false;
            Debug.Log($"VG-INFO device {SystemInfo.graphicsDeviceName} ({SystemInfo.graphicsDeviceType})");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            Directory.CreateDirectory(OutFolder);
            var feature = AssetDatabase.LoadAllAssetsAtPath("Assets/Settings/VG_URP_Renderer.asset").OfType<VirtualGeometryRendererFeature>().First();
            var settings = feature.settings;
            var saved = (settings.maxVisibleClusters, settings.maxVisibleClustersBudget, settings.handleListOverflow,
                settings.lodThresholdPx, settings.forceStubCulling, settings.debugView);
            settings.forceStubCulling = false;
            settings.lodThresholdPx = 1f;
            settings.debugView = VGDebugView.None;

            var handles = new List<int>(Filler + Trees + 1);
            var forest = new List<int>(Trees + 1);
            var cameras = new List<GameObject>();
            GameObject sun = null;
            try
            {
                var (before, after) = FacingOnly ? (default(Meshes), default(Meshes)) : BuilderChecks();
                if (!FacingOnly) RealMeshChecks();

                sun = new GameObject("VG Scale Sun");
                var light = sun.AddComponent<Light>();
                light.type = LightType.Directional;
                light.shadows = LightShadows.Soft;
                sun.transform.rotation = Quaternion.Euler(50f, 30f, 0f);
                s_Target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                s_Target.Create();

                bool castShadows = feature.castShadows;
                feature.castShadows = true;
                try { FacingChecks(settings, sun, cameras); }
                finally
                {
                    Raster.VGGpuRaster.BaseMaps = null;
                    feature.castShadows = castShadows;
                    settings.lodThresholdPx = 1f;
                    sun.transform.rotation = Quaternion.Euler(50f, 30f, 0f);
                    VGScene.RemoveAllInstances();
                    VGScene.EnsureGpuData();
                }
                if (FacingOnly) return;

                // Filler first: indices 0 .. 4,749,999, far behind and below the camera (outside every view and cascade).
                var watch = Stopwatch.StartNew();
                var rand = new System.Random(7);
                var grey = new[] { Material(new Color(0.5f, 0.5f, 0.5f)) };
                for (int i = 0; i < Filler; i++)
                    handles.Add(VGScene.AddInstance(after.rock, Matrix4x4.Translate(new Vector3(rand.Next(-3000, 3000), -2000f, -3000f - rand.Next(0, 3000))), grey));
                AddForest(before, forest);
                VGScene.EnsureGpuData();
                Debug.Log($"VG-INFO scene: {VGScene.InstanceCount:N0} instances ({Filler:N0} filler, {Trees:N0} trees, 1 terrain), {VGScene.ClusterCount:N0} clusters, registered and uploaded in {watch.Elapsed.TotalSeconds:F1} s");
                Check(VGScene.InstanceCount == Filler + Trees + 1, $"5M scene: {VGScene.InstanceCount:N0} instances live");

                // ---- before: old builder (no seam collapses) and lists that drop on overflow ----
                settings.handleListOverflow = false;
                settings.maxVisibleClusters = TestCapacity;
                settings.maxVisibleClustersBudget = TestBudget;
                var cam = NewCamera(cameras, "VG Scale Before");
                Frame f = null;
                for (int i = 0; i < 3; i++) f = Render(cam);
                var b = Measure(cam, f, "before");
                Capture("farfield_before");
                Check(s_DispatchErrors == 0 && b.maxInstance >= OneDimensionalLimit,
                    $"5M before: no dispatch error ({s_DispatchErrors}), visible instance indices up to {b.maxInstance:N0} (a 1D dispatch stops at {OneDimensionalLimit:N0})");

                // ---- after: builder with seam collapses, overflow handling on ----
                ReplaceForest(after, forest);
                settings.handleListOverflow = true;
                cam = NewCamera(cameras, "VG Scale After");
                var conv = Converge(cam, 40, out f);
                var a = Measure(cam, f, "after");
                Capture("farfield_after");
                double ms = TimeFrames(cam, 10);
                Debug.Log($"VG-INFO after: {ms:F1} ms a frame at {W}x{H} with shadows, synchronized wall time over 10 frames (editor, batch mode)");
                Check(s_DispatchErrors == 0 && a.maxInstance >= OneDimensionalLimit,
                    $"5M after: no dispatch error, visible instance indices up to {a.maxInstance:N0}");
                Check(conv.converged && a.coverage >= 0.999,
                    $"far field after: {(conv.converged ? "no drops" : "still dropping")} after {conv.frames} frames, capacity {conv.capacity:N0}, pressure {conv.pressure:F2}; ground coverage {a.coverage:P2} (before {b.coverage:P2})");
                Check(a.farClustersPerTree > 0 && a.farClustersPerTree <= 2.0,
                    $"far trees (> 600 m): {a.farClustersPerTree:F2} clusters each (before {b.farClustersPerTree:F2}); {a.trees:N0} trees drawn");

                // ---- stress: lists far too small; growth to the budget, then pressure ----
                settings.maxVisibleClusters = StressCapacity;
                settings.maxVisibleClustersBudget = StressBudget;
                cam = NewCamera(cameras, "VG Scale Stress");
                var st = Converge(cam, 60, out f);
                var s = Measure(cam, f, "stress");
                Capture("farfield_stress");
                Check(st.converged && st.capacity == StressBudget && s.coverage >= 0.999,
                    $"stress (capacity {StressCapacity:N0}, budget {StressBudget:N0}): {(st.converged ? "no drops" : "still dropping")} after {st.frames} frames, grew to {st.capacity:N0}, " +
                    $"pressure {st.pressure:F1} (LOD x{Mathf.Min(st.pressure, 8f):F1}, instances under {Mathf.Max(0.5f * (st.pressure / 8f - 1f), 0f):F1} px skipped); ground coverage {s.coverage:P2}, {s.trees:N0} trees drawn");
                Check(s_ListWarnings == 1, $"one-time overflow warning: logged {s_ListWarnings} time(s)");
                Check(s_DispatchErrors == 0 && s_OtherErrors == 0, $"errors during the scale test: {s_DispatchErrors} dispatch, {s_OtherErrors} other");
            }
            finally
            {
                (settings.maxVisibleClusters, settings.maxVisibleClustersBudget, settings.handleListOverflow,
                    settings.lodThresholdPx, settings.forceStubCulling, settings.debugView) = saved;
                foreach (var h in forest) VGScene.RemoveInstance(h);
                foreach (var h in handles) VGScene.RemoveInstance(h);
                VGScene.EnsureGpuData();
                VGScene.ReleaseGpuData();
                foreach (var c in cameras) UnityEngine.Object.DestroyImmediate(c);
                if (sun != null) UnityEngine.Object.DestroyImmediate(sun);
                if (s_Target != null) s_Target.Release();
                GC.Collect();
            }
        }

        // ---------------------------------------------------------------- scene
        internal static float Ground(float x, float z) =>
            18f * Mathf.Sin(x * 0.0021f) * Mathf.Cos(z * 0.0017f) + 9f * Mathf.Sin(x * 0.0063f + z * 0.0041f);

        internal static VGMaterial Material(Color c)
        {
            var m = VGMaterial.Default;
            m.baseColor = VGMaterial.ShaderColor(c);
            m.smoothness = 0.2f;
            return m;
        }

        static readonly List<Matrix4x4> s_TreeMatrices = new List<Matrix4x4>();

        static void AddForest(Meshes m, List<int> forest)
        {
            var rand = new System.Random(11);
            s_TreeMatrices.Clear();
            for (int i = 0; i < Trees; i++)
            {
                float x = (float)(rand.NextDouble() * 10000.0 - 5000.0), z = (float)(50.0 + rand.NextDouble() * 5950.0);
                float scale = 0.8f + 0.6f * (float)rand.NextDouble();
                s_TreeMatrices.Add(Matrix4x4.TRS(new Vector3(x, Ground(x, z) - 0.5f, z), Quaternion.Euler(0f, (float)rand.NextDouble() * 360f, 0f), Vector3.one * scale));
            }
            Place(m, forest);
        }

        static void ReplaceForest(Meshes m, List<int> forest)
        {
            foreach (var h in forest) VGScene.RemoveInstance(h);
            forest.Clear();
            Place(m, forest);
        }

        static void Place(Meshes m, List<int> forest)
        {
            var green = new[] { Material(new Color(0.18f, 0.42f, 0.16f)) };
            var soil = new[] { Material(new Color(0.42f, 0.33f, 0.22f)) };
            foreach (var t in s_TreeMatrices) forest.Add(VGScene.AddInstance(m.tree, t, green));
            forest.Add(VGScene.AddInstance(m.ground, Matrix4x4.identity, soil)); // last index
        }

        static GameObject NewCamera(List<GameObject> all, string name)
        {
            var go = new GameObject(name);
            all.Add(go);
            var camera = go.AddComponent<Camera>();
            camera.enabled = false;
            camera.targetTexture = s_Target;
            camera.fieldOfView = 55f;
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 9000f;
            // Like the showcase's canopy_horizon shot: well above the canopy, looking out to the horizon.
            var eye = new Vector3(0f, Ground(0f, -10f) + 110f, -10f);
            go.transform.position = eye;
            go.transform.LookAt(new Vector3(0f, Ground(0f, 2000f), 2000f));
            return go;
        }

        // ---------------------------------------------------------------- frames
        sealed class Frame
        {
            public uint[] Counters = new uint[VGConstants.CounterWordCount];
            public int Capacity;
        }

        static Frame Render(GameObject go)
        {
            VGCullingDebug.LastView = null;
            RenderPipeline.SubmitRenderRequest(go.GetComponent<Camera>(), new UniversalRenderPipeline.SingleCameraRequest { destination = s_Target });
            var view = VGCullingDebug.LastView ?? throw new InvalidOperationException("the GPU culler did not run");
            var f = new Frame { Capacity = view.MaxVisibleClusters };
            view.Counters.GetData(f.Counters); // waits for the GPU
            AsyncGPUReadback.WaitAllRequests(); // runs the overflow feedback callbacks
            return f;
        }

        static float Pressure(Frame f)
        {
            float p = BitConverter.Int32BitsToSingle((int)f.Counters[CntPressure]);
            return p >= 1f ? p : 1f;
        }

        struct Convergence { public bool converged; public int frames, capacity; public float pressure; }

        // Renders until no frame has dropped work for 4 frames in a row at a stable capacity.
        static Convergence Converge(GameObject cam, int maxFrames, out Frame last)
        {
            uint previousOverflow = uint.MaxValue;
            int stable = 0, previousCapacity = -1;
            last = null;
            var log = new List<string>();
            for (int i = 1; i <= maxFrames; i++)
            {
                last = Render(cam);
                uint overflow = last.Counters[CntOverflowFrames];
                uint demand = Math.Max(Math.Max(last.Counters[CntSwDemand], last.Counters[CntHwDemand]), last.Counters[CntOccludedClusters]);
                log.Add($"{i}:{demand / 1000}k/{last.Capacity / 1024}K p{Pressure(last):F1}");
                stable = overflow == previousOverflow && last.Capacity == previousCapacity ? stable + 1 : 0;
                previousOverflow = overflow; previousCapacity = last.Capacity;
                if (stable >= 4 && i >= 6)
                {
                    Debug.Log($"VG-INFO {cam.name} frames (demand/capacity, pressure): {string.Join(" ", log)}");
                    return new Convergence { converged = true, frames = i, capacity = last.Capacity, pressure = Pressure(last) };
                }
            }
            Debug.Log($"VG-INFO {cam.name} frames (demand/capacity, pressure): {string.Join(" ", log)}");
            return new Convergence { converged = false, frames = maxFrames, capacity = last.Capacity, pressure = Pressure(last) };
        }

        struct Result { public double coverage, farClustersPerTree; public long maxInstance, trees; }

        static Result Measure(GameObject cam, Frame f, string label)
        {
            var view = VGCullingDebug.LastView;
            var c = f.Counters;
            int sw = (int)c[VGConstants.CntSwTotal], hw = (int)c[VGConstants.CntHwTotal];
            var list = new VGVisibleCluster[Math.Max(sw, hw)];
            long triangles = 0, maxInstance = -1;
            var perTree = new Dictionary<uint, int>();
            var clusters = VGScene.Clusters;
            var instances = VGScene.Instances;
            Vector3 eye = cam.transform.position;
            foreach (var (buffer, count) in new[] { (view.SwClusters, sw), (view.HwClusters, hw) })
            {
                if (count == 0) continue;
                buffer.GetData(list, 0, 0, count);
                for (int i = 0; i < count; i++)
                {
                    var v = list[i];
                    triangles += clusters[(int)v.clusterIndex].TriangleCount;
                    maxInstance = Math.Max(maxInstance, v.instanceIndex);
                    if (v.instanceIndex >= Filler && v.instanceIndex < Filler + Trees)
                    {
                        perTree.TryGetValue(v.instanceIndex, out int n);
                        perTree[v.instanceIndex] = n + 1;
                    }
                }
            }
            long far = 0, farClusters = 0;
            foreach (var kv in perTree)
            {
                var inst = instances[(int)kv.Key];
                var p = new Vector3(inst.localToWorld0.w, inst.localToWorld1.w, inst.localToWorld2.w);
                if ((p - eye).magnitude > 600f) { far++; farClusters += kv.Value; }
            }

            // Coverage of the bottom 40% of the image, which the terrain fills completely when nothing is dropped.
            // Vis-buffer rows follow the GPU projection: with a Y-flipped one (Vulkan, D3D) row 0 is the image bottom.
            var vis = new uint[W * H * 2];
            VGGpuRaster().GetData(vis);
            bool flipped = GL.GetGPUProjectionMatrix(cam.GetComponent<Camera>().projectionMatrix, true).m11 < 0f;
            int y0 = flipped ? 0 : (int)(H * 0.6f), y1 = flipped ? (int)(H * 0.4f) : H;
            long covered = 0, total = 0, anywhere = 0;
            for (int y = y0; y < y1; y++)
                for (int x = 0; x < W; x++, total++)
                    if (vis[2 * (y * W + x) + 1] != 0) covered++;
            for (int i = 0; i < W * H; i++) if (vis[2 * i + 1] != 0) anywhere++;
            var r = new Result
            {
                coverage = (double)covered / total, maxInstance = maxInstance, trees = perTree.Count,
                farClustersPerTree = far > 0 ? (double)farClusters / far : 0,
            };
            uint demand = Math.Max(Math.Max(c[CntSwDemand], c[CntHwDemand]), c[CntOccludedClusters]);
            Debug.Log($"VG-INFO {label}: clusters drawn {sw + hw:N0} (SW {sw:N0}, HW {hw:N0}) of {c[CntSwDemand] + c[CntHwDemand]:N0} wanted " +
                $"(largest list demand {demand:N0}, capacity {f.Capacity:N0}), triangles drawn {triangles:N0}, trees drawn {perTree.Count:N0}, " +
                $"far trees {far:N0} at {r.farClustersPerTree:F2} clusters each, ground coverage {r.coverage:P2} (whole image {(double)anywhere / (W * H):P1} covered, flipped rows {flipped}), pressure {Pressure(f):F2}, batch drops {c[CntBatchDrops]}");
            return r;
        }

        static GraphicsBuffer VGGpuRaster() => Raster.VGGpuRaster.LastVisBuffer ?? throw new InvalidOperationException("no vis buffer");

        static double TimeFrames(GameObject go, int frames)
        {
            var camera = go.GetComponent<Camera>();
            var watch = new Stopwatch();
            for (int i = -2; i < frames; i++)
            {
                if (i == 0) watch.Start();
                RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = s_Target });
                AsyncGPUReadback.Request(s_Target, 0, 0, 1, 0, 1, 0, 1).WaitForCompletion();
            }
            return watch.Elapsed.TotalMilliseconds / frames;
        }

        static void Capture(string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            var tex = new Texture2D(W, H, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
            tex.Apply();
            RenderTexture.active = previous;
            string path = Path.Combine(OutFolder, name + ".jpg");
            File.WriteAllBytes(path, tex.EncodeToJPG(88));
            UnityEngine.Object.DestroyImmediate(tex);
            Debug.Log($"VG-INFO capture {Path.GetFullPath(path)}");
        }

        // ---------------------------------------------------------------- facing
        // A bumpy 40 x 200 m strip seen at a grazing angle: its near clusters are larger than swMaxExtentPx (HW path),
        // its far ones smaller (SW path). LOD threshold 0 keeps leaf clusters everywhere so the split does not depend on LOD.
        static void FacingChecks(VGSettings settings, GameObject sun, List<GameObject> cameras)
        {
            var quads = new List<Quad>();
            // Ridges across x only, slopes under 5 degrees: from the back views below no face turns towards the camera
            // (steeper bumps seen this grazingly really do show front faces from below), and LOD keeps an error above 0.
            float Bump(float x, float z) => 0.02f * Mathf.Sin(x * 4.1f);
            for (int j = 0; j < 400; j++)
            for (int i = 0; i < 80; i++)
            {
                float x0 = -20f + 0.5f * i, z0 = -100f + 0.5f * j, x1 = x0 + 0.5f, z1 = z0 + 0.5f;
                quads.Add(new Quad
                {
                    a = new Vector3(x0, Bump(x0, z0), z0), b = new Vector3(x1, Bump(x1, z0), z0),
                    c = new Vector3(x1, Bump(x1, z1), z1), d = new Vector3(x0, Bump(x0, z1), z1), outward = Vector3.up,
                });
            }
            var plane = VGMeshBuilder.Build(Faceted("VGScaleFacingStrip", quads));
            var oneSided = new[] { Material(new Color(0.6f, 0.6f, 0.6f)) };
            var twoSided = new[] { Material(new Color(0.6f, 0.6f, 0.6f)) };
            twoSided[0].TwoSided = true;
            settings.lodThresholdPx = 0f;

            // Alpha clip: slice 0 transparent for u < 0.5, slice 1 an alpha ramp along u; no mips, point filtering.
            var alphaMaps = AlphaTestMaps();
            Raster.VGGpuRaster.BaseMaps = alphaMaps;
            VGMaterial[] Clipped(uint slice, bool clip, bool both, float cutoff = 0.5f)
            {
                var m = Material(new Color(0.6f, 0.6f, 0.6f));
                m.baseMapSlice = slice;
                m.AlphaClip = clip;
                m.TwoSided = both;
                if (cutoff != 0.5f) m.AlphaCutoff = cutoff;
                return new[] { m };
            }
            var halfClip = Clipped(0, true, false);
            var halfClipTwo = Clipped(0, true, true);
            var rampClip = Clipped(1, true, false, 0.75f);
            var mapNoFlag = Clipped(0, false, false);
            var flagNoMap = Clipped(VGConstants.InvalidIndex, true, false);

            var go = NewCamera(cameras, "VG Facing");
            go.GetComponent<Camera>().farClipPlane = 1000f;
            var vis = new uint[W * H * 2];
            (long sw, long hw) Shot(int handle, VGMaterial[] materials, float eyeY)
            {
                VGScene.SetMaterials(handle, materials);
                go.transform.position = new Vector3(0f, eyeY, -103f);
                go.transform.LookAt(new Vector3(0f, 0f, -60f));
                Render(go); Render(go); // the second frame has history
                VGGpuRaster().GetData(vis);
                long sw = 0, hw = 0;
                for (int i = 0; i < W * H; i++)
                    if (vis[2 * i + 1] != 0) { if ((vis[2 * i] & VGConstants.VisIdHardwareBit) != 0) hw++; else sw++; }
                return (sw, hw);
            }
            string Px((long sw, long hw) c) => $"SW {c.sw:N0} px + HW {c.hw:N0} px";
            bool Near(long a, long b, double tolerance = 0.03) => Math.Abs(a - b) <= Math.Max(a, b) * tolerance;

            int strip = VGScene.AddInstance(plane, Matrix4x4.identity, oneSided);
            var frontOne = Shot(strip, oneSided, 6f);
            var backOne = Shot(strip, oneSided, -6f);
            var frontTwo = Shot(strip, twoSided, 6f);
            var backTwo = Shot(strip, twoSided, -6f);
            Capture("facing_back_two_sided");
            VGScene.RemoveInstance(strip);
            int mirrored = VGScene.AddInstance(plane, Matrix4x4.Scale(new Vector3(-1f, 1f, 1f)), oneSided);
            var frontMirror = Shot(mirrored, oneSided, 6f);
            var backMirror = Shot(mirrored, oneSided, -6f);
            VGScene.RemoveInstance(mirrored);
            long front = frontOne.sw + frontOne.hw;

            Check(frontOne.sw > 1000 && frontOne.hw > 1000,
                $"facing: one mesh on both rasterisers, front: {Px(frontOne)}");
            Check(backOne.sw == 0 && backOne.hw == 0,
                $"facing: one-sided back faces culled by both rasterisers: {Px(backOne)} from behind");
            Check(Near(frontTwo.sw + frontTwo.hw, front) && backTwo.sw > 1000 && backTwo.hw > 1000 && Near(backTwo.sw + backTwo.hw, front, 0.05),
                $"facing: two-sided drawn from both sides by both rasterisers: front {Px(frontTwo)}, back {Px(backTwo)} (one-sided front {front:N0} px)");
            Check(Near(frontMirror.sw + frontMirror.hw, front) && backMirror.sw + backMirror.hw == 0,
                $"facing: mirrored instance (scale x -1) keeps its true front faces: front {Px(frontMirror)}, back {Px(backMirror)}");

            // ---- alpha clip on both rasterisers ----
            int clipStrip = VGScene.AddInstance(plane, Matrix4x4.identity, halfClip);
            var half = Shot(clipStrip, halfClip, 6f);
            Capture("alpha_clip_half");
            var halfBack = Shot(clipStrip, halfClipTwo, -6f);
            var halfBackOne = Shot(clipStrip, halfClip, -6f);
            var ramp = Shot(clipStrip, rampClip, 6f);
            var noFlag = Shot(clipStrip, mapNoFlag, 6f);
            var noMap = Shot(clipStrip, flagNoMap, 6f);
            VGScene.RemoveInstance(clipStrip);
            double Ratio(long a, long b) => b > 0 ? (double)a / b : 0.0;
            bool Within(double r, double target, double tolerance) => Math.Abs(r - target) <= tolerance;
            double halfSw = Ratio(half.sw, frontOne.sw), halfHw = Ratio(half.hw, frontOne.hw);
            double backSw = Ratio(halfBack.sw, backTwo.sw), backHw = Ratio(halfBack.hw, backTwo.hw);
            double rampSw = Ratio(ramp.sw, frontOne.sw), rampHw = Ratio(ramp.hw, frontOne.hw);
            Debug.Log($"VG-INFO alpha clip: half map front {Px(half)} (of {Px(frontOne)}), two-sided back {Px(halfBack)} (of {Px(backTwo)}), one-sided back {Px(halfBackOne)}, " +
                $"ramp cutoff 0.75 {Px(ramp)}, map without flag {Px(noFlag)}, flag without map {Px(noMap)}");
            Check(Within(halfSw, 0.5, 0.1) && Within(halfHw, 0.5, 0.1),
                $"alpha clip: half-transparent base map covers half the pixels, SW {halfSw:P1}, HW {halfHw:P1} (expected 50%)");
            Check(Within(backSw, 0.5, 0.1) && Within(backHw, 0.5, 0.1) && halfBackOne.sw + halfBackOne.hw == 0,
                $"alpha clip with two-sided: back faces half covered, SW {backSw:P1}, HW {backHw:P1}; one-sided back still culled ({halfBackOne.sw + halfBackOne.hw} px)");
            Check(Within(rampSw, 0.25, 0.08) && Within(rampHw, 0.25, 0.08),
                $"alpha clip cutoff 0.75 on an alpha ramp: SW {rampSw:P1}, HW {rampHw:P1} (expected 25%)");
            Check(Near(noFlag.sw + noFlag.hw, front) && Near(noMap.sw + noMap.hw, front),
                $"alpha clip off: base map without the flag {Px(noFlag)}, flag without a base map {Px(noMap)}, both like the plain strip ({front:N0} px)");

            // Shadows: the strip as a roof 10 m up, under a nearly overhead sun, over the strip as a floor; the camera
            // between them looks at the floor. A one-sided roof casts only when its front faces the light.
            sun.transform.rotation = Quaternion.Euler(80f, 0f, 0f); // nearly overhead; the roof's shadow still covers the view
            VGScene.AddInstance(plane, Matrix4x4.identity, oneSided);
            go.transform.position = new Vector3(0f, 5f, -60f);
            go.transform.rotation = Quaternion.Euler(90f, 0f, 0f);
            var up = Matrix4x4.Translate(new Vector3(0f, 10f, 0f));
            var down = up * Matrix4x4.Rotate(Quaternion.Euler(0f, 0f, 180f));
            float Lit(Matrix4x4? roof, VGMaterial[] materials)
            {
                int h = roof.HasValue ? VGScene.AddInstance(plane, roof.Value, materials) : -1;
                Render(go); Render(go); Render(go);
                var previous = RenderTexture.active;
                RenderTexture.active = s_Target;
                var tex = new Texture2D(W, H, TextureFormat.RGB24, false);
                tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
                RenderTexture.active = previous;
                double sum = 0;
                var px = tex.GetPixels32();
                foreach (var c in px) sum += 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
                UnityEngine.Object.DestroyImmediate(tex);
                if (h >= 0) VGScene.RemoveInstance(h);
                return (float)(sum / px.Length);
            }
            float open = Lit(null, oneSided);
            float upOne = Lit(up, oneSided), downOne = Lit(down, oneSided), downTwo = Lit(down, twoSided);
            float upClip = Lit(up, halfClip), upNoFlag = Lit(up, mapNoFlag);
            Debug.Log($"VG-INFO facing shadows: floor luminance open {open:F1}, roof front to the sun {upOne:F1}, roof back to the sun {downOne:F1}, same two-sided {downTwo:F1}");
            Check(upOne < 0.7f * open && downOne > 0.95f * open && downTwo < 0.7f * open,
                $"facing shadows: one-sided roof casts with its front to the sun ({upOne / open:P0} of open floor) and not with its back ({downOne / open:P0}); two-sided casts either way ({downTwo / open:P0})");
            float through = (upClip - upOne) / Mathf.Max(open - upOne, 1e-3f);
            Debug.Log($"VG-INFO alpha clip shadows: floor luminance open {open:F1}, solid roof {upOne:F1}, half-clipped roof {upClip:F1}, map without flag {upNoFlag:F1}");
            Check(through > 0.3f && through < 0.7f && upNoFlag < 0.7f * open,
                $"alpha clip shadows: a half-clipped roof lets {through:P0} of the light through the VG shadow caster (expected about 50%); without the flag it casts fully ({upNoFlag / open:P0} of open floor)");
            Raster.VGGpuRaster.BaseMaps = null;
            UnityEngine.Object.DestroyImmediate(alphaMaps);
        }

        // Slice 0: alpha 0 for u < 0.5, 1 above. Slice 1: alpha (x + 0.5) / 64 along u. 64 x 64, no mips, point filtering.
        static Texture2DArray AlphaTestMaps()
        {
            const int n = 64;
            var maps = new Texture2DArray(n, n, 2, TextureFormat.RGBA32, false, true)
            { name = "VG alpha test maps", filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp, hideFlags = HideFlags.DontSave };
            var half = new Color32[n * n];
            var ramp = new Color32[n * n];
            for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
            {
                half[y * n + x] = new Color32(255, 255, 255, (byte)(x < n / 2 ? 0 : 255));
                ramp[y * n + x] = new Color32(255, 255, 255, (byte)Mathf.RoundToInt((x + 0.5f) / n * 255f));
            }
            maps.SetPixels32(half, 0);
            maps.SetPixels32(ramp, 1);
            maps.Apply(false, true);
            return maps;
        }

        // ---------------------------------------------------------------- builder
        // The synthetic meshes here split normals and UVs at every face, so every edge is a UV seam. The builder
        // protects UV seams by default (VGBuildSettings.collapseUvSeams off), which leaves such a mesh at LOD 0; these
        // checks are about collapsing across seams at all, so they opt in.
        internal static VGBuildSettings FacetedSettings(int rootMinTriangles = 16) =>
            new VGBuildSettings { collapseUvSeams = true, rootMinTriangles = rootMinTriangles };

        static (Meshes before, Meshes after) BuilderChecks()
        {
            var old = new VGBuildSettings { simplifyAcrossSeams = false };
            var tree = Tree();
            var ground = GroundMesh();
            var rockMesh = Faceted("VGScaleRock", Sphere(Vector3.zero, 1f, 6, 4, 0f));

            var treeOld = VGMeshBuilder.Build(tree, old);
            var treeNew = VGMeshBuilder.Build(tree, FacetedSettings());
            var groundOld = VGMeshBuilder.Build(ground, old);
            var groundNew = VGMeshBuilder.Build(ground, FacetedSettings());
            var rock = VGMeshBuilder.Build(rockMesh, FacetedSettings());
            Describe("tree, old builder", treeOld);
            Describe("terrain, old builder", groundOld);
            bool treeCutsOk = VGBuilderValidation.CutsOk(treeNew, false, out string treeCuts);
            Check(Roots(treeNew) <= 2 && treeNew.lodLevelCount > 1 && treeCutsOk,
                $"split-attribute tree: {Describe("new builder", treeNew)}; was {treeOld.lodLevelCount} level(s), {Roots(treeOld)} roots. Cuts {treeCuts}");
            bool groundCutsOk = VGBuilderValidation.CutsOk(groundNew, false, out string groundCuts);
            Check(groundNew.lodLevelCount > 1 && Roots(groundNew) < Roots(groundOld) / 8 && groundCutsOk,
                $"split-attribute terrain: {Describe("new builder", groundNew)}; was {Roots(groundOld)} roots. Cuts {groundCuts}");

            // Closed and faceted: collapsing across seams must not open cracks (group borders stay locked).
            var ball = VGMeshBuilder.Build(Faceted("VGScaleFacetedBall", Sphere(Vector3.zero, 1f, 96, 48, 0.12f)), FacetedSettings());
            bool ballCutsOk = VGBuilderValidation.CutsOk(ball, true, out string ballCuts);
            Check(ball.lodLevelCount > 1 && Roots(ball) <= 2 && ballCutsOk,
                $"closed faceted sphere: {Describe("new builder", ball)}. Cuts {ballCuts}");
            return (new Meshes { tree = treeOld, ground = groundOld, rock = rock }, new Meshes { tree = treeNew, ground = groundNew, rock = rock });
        }

        static int Roots(VGMeshAsset a) => a.clusters.Count(c => c.parentLodError >= VGConstants.InfiniteError);

        static string Describe(string label, VGMeshAsset a)
        {
            int rootTris = a.clusters.Where(c => c.parentLodError >= VGConstants.InfiniteError).Sum(c => c.TriangleCount);
            string s = $"{label}: {a.SourceTriangleCount:N0} triangles, {a.clusters.Length:N0} clusters, {a.lodLevelCount} levels, {Roots(a):N0} roots ({rootTris:N0} root triangles)";
            Debug.Log("VG-INFO " + s);
            return s;
        }

        // Rebuilds LOD 0 of real .vgeo files (e.g. the showcase's jungle parts) with and without seam collapses.
        static void RealMeshChecks()
        {
            string env = Environment.GetEnvironmentVariable("VG_SCALE_REAL_VGEO");
            if (string.IsNullOrEmpty(env)) { Debug.Log("VG-INFO VG_SCALE_REAL_VGEO not set: real-mesh rebuild skipped"); return; }
            foreach (var path in env.Split(';').Where(p => p.Length > 0))
            {
                if (!File.Exists(path)) { Debug.Log($"VG-INFO {path} not found: skipped"); continue; }
                var mesh = LeafMesh(path, out int storedLevels, out int storedRoots);
                var watch = Stopwatch.StartNew();
                var built = VGMeshBuilder.Build(mesh);
                double s = watch.Elapsed.TotalSeconds;
                var old = VGMeshBuilder.Build(mesh, new VGBuildSettings { simplifyAcrossSeams = false });
                string name = Path.GetFileNameWithoutExtension(path);
                Check(Roots(built) * 10 <= Math.Max(Roots(old), 10) && built.lodLevelCount > old.lodLevelCount,
                    $"real mesh {name}: stored file {storedLevels} level(s), {storedRoots:N0} roots; rebuilt old {old.lodLevelCount} level(s), {Roots(old):N0} roots; " +
                    $"{Describe("new builder", built)} in {s:F1} s");
                UnityEngine.Object.DestroyImmediate(mesh);
            }
        }

        static Mesh LeafMesh(string path, out int levels, out int roots)
        {
            using var r = new BinaryReader(File.OpenRead(path));
            if (r.ReadUInt32() != 0x4F454756) throw new InvalidDataException(path + ": not a .vgeo file");
            r.ReadInt32(); r.ReadInt32(); r.ReadInt32();
            for (int i = 0; i < 6; i++) r.ReadSingle();
            levels = r.ReadInt32();
            int slots = Math.Max(1, r.ReadInt32());
            r.ReadInt32(); r.ReadString(); r.ReadInt64();
            int nc = r.ReadInt32(), nv = r.ReadInt32(), nt = r.ReadInt32();
            var clusters = MemoryMarshal.Cast<byte, VGCluster>(r.ReadBytes(nc * VGLayout.ClusterStride)).ToArray();
            var verts = MemoryMarshal.Cast<byte, VGVertex>(r.ReadBytes(nv * VGLayout.VertexStride)).ToArray();
            var tris = MemoryMarshal.Cast<byte, uint>(r.ReadBytes(nt * 4)).ToArray();
            roots = clusters.Count(c => c.parentLodError >= VGConstants.InfiniteError);
            var positions = new List<Vector3>(); var normals = new List<Vector3>(); var uvs = new List<Vector2>();
            var indices = new List<int>[slots];
            for (int s = 0; s < slots; s++) indices[s] = new List<int>();
            foreach (var c in clusters)
            {
                if (c.LodLevel != 0) continue;
                int b = positions.Count;
                for (int v = 0; v < c.VertexCount; v++)
                {
                    var vx = verts[c.vertexOffset + v];
                    positions.Add(vx.position); normals.Add(VGPacking.DecodeOctNormal(vx.normalOct)); uvs.Add(vx.uv);
                }
                var list = indices[Math.Min(c.MaterialSlot, slots - 1)];
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(tris[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    list.Add(b + i0); list.Add(b + i1); list.Add(b + i2);
                }
            }
            var mesh = new Mesh { name = Path.GetFileNameWithoutExtension(path), indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions); mesh.SetNormals(normals); mesh.SetUVs(0, uvs);
            mesh.subMeshCount = slots;
            for (int s = 0; s < slots; s++) mesh.SetTriangles(indices[s], s);
            return mesh;
        }

        // ---------------------------------------------------------------- procedural meshes
        // A quad list (4 corners each, any winding) plus an outward reference point per quad.
        struct Quad { public Vector3 a, b, c, d, outward; }

        // Every quad gets its own 4 vertices: flat normal and 0..1 UVs, so each position has up to 4 attribute
        // variants and every edge is an attribute seam (what the jungle exports look like).
        static Mesh Faceted(string name, List<Quad> quads)
        {
            var positions = new List<Vector3>(quads.Count * 4);
            var normals = new List<Vector3>(quads.Count * 4);
            var uvs = new List<Vector2>(quads.Count * 4);
            var triangles = new List<int>(quads.Count * 6);
            foreach (var q in quads)
            {
                Vector3 a = q.a, b = q.b, c = q.c, d = q.d;
                Vector3 n = Vector3.Cross(c - a, d - b);
                if (Vector3.Dot(n, q.outward) < 0f) { (b, d) = (d, b); n = -n; }
                n = n.sqrMagnitude > 0f ? n.normalized : Vector3.up;
                int i = positions.Count;
                positions.AddRange(new[] { a, b, c, d });
                normals.AddRange(new[] { n, n, n, n });
                uvs.AddRange(new[] { new Vector2(0, 0), new Vector2(1, 0), new Vector2(1, 1), new Vector2(0, 1) });
                // Unity front faces: Cross(v1 - v0, v2 - v0) points to the viewer.
                if (Vector3.Dot(Vector3.Cross(b - a, c - a), n) >= 0f) triangles.AddRange(new[] { i, i + 1, i + 2, i, i + 2, i + 3 });
                else triangles.AddRange(new[] { i, i + 2, i + 1, i, i + 3, i + 2 });
            }
            var mesh = new Mesh { name = name, indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions); mesh.SetNormals(normals); mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            return mesh;
        }

        // Latitude-longitude sphere; positions come from one table so seams and poles weld exactly.
        static List<Quad> Sphere(Vector3 center, float radius, int segments, int rings, float bumps)
        {
            var p = new Vector3[rings + 1, segments];
            for (int i = 0; i <= rings; i++)
            for (int j = 0; j < segments; j++)
            {
                if (i == 0 || i == rings) { p[i, j] = center + new Vector3(0f, i == 0 ? radius : -radius, 0f); continue; }
                float theta = Mathf.PI * i / rings, phi = 2f * Mathf.PI * j / segments;
                float r = radius * (1f + bumps * Mathf.Sin(5f * theta) * Mathf.Cos(3f * phi));
                p[i, j] = center + r * new Vector3(Mathf.Sin(theta) * Mathf.Cos(phi), Mathf.Cos(theta), Mathf.Sin(theta) * Mathf.Sin(phi));
            }
            var quads = new List<Quad>();
            for (int i = 0; i < rings; i++)
            for (int j = 0; j < segments; j++)
            {
                int k = (j + 1) % segments;
                var q = new Quad { a = p[i, j], b = p[i, k], c = p[i + 1, k], d = p[i + 1, j] };
                q.outward = (q.a + q.b + q.c + q.d) * 0.25f - center;
                quads.Add(q);
            }
            return quads;
        }

        internal static Mesh Tree()
        {
            var quads = Sphere(new Vector3(0f, 8f, 0f), 4f, 32, 16, 0.15f);
            const int seg = 12, rings = 4;
            for (int i = 0; i < rings; i++)
            for (int j = 0; j < seg; j++)
            {
                Vector3 P(int ii, int jj)
                {
                    float phi = 2f * Mathf.PI * (jj % seg) / seg;
                    return new Vector3(0.5f * Mathf.Cos(phi), 5f * ii / rings, 0.5f * Mathf.Sin(phi));
                }
                var q = new Quad { a = P(i, j), b = P(i, j + 1), c = P(i + 1, j + 1), d = P(i + 1, j) };
                var m = (q.a + q.b + q.c + q.d) * 0.25f;
                q.outward = new Vector3(m.x, 0f, m.z);
                quads.Add(q);
            }
            return Faceted("VGScaleTree", quads);
        }

        internal static Mesh GroundMesh()
        {
            const int n = 256;
            const float half = 6500f;
            var p = new Vector3[n + 1, n + 1];
            for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++)
            {
                float x = -half + 2f * half * i / n, z = -half + 2f * half * j / n;
                p[i, j] = new Vector3(x, Ground(x, z), z);
            }
            var quads = new List<Quad>(n * n);
            for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                quads.Add(new Quad { a = p[i, j], b = p[i + 1, j], c = p[i + 1, j + 1], d = p[i, j + 1], outward = Vector3.up });
            return Faceted("VGScaleTerrain", quads);
        }
    }
}
