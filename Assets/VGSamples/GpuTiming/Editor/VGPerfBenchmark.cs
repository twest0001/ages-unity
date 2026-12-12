// Before and after GPU times of the virtual geometry passes for the 60 fps showcase (item 96). Needs graphics, Vulkan
// and the Linux editor (timestamps from VGGpuTimer):
//   -executeMethod VirtualGeometry.Diagnostics.VGPerfBenchmark.Run    (also a step of VGScaleValidation.RunAll)
//
// Every scene and view renders the same frames under configurations that switch the savings on one at a time, from
// "baseline" (all off, as before) to "all on" (the defaults). Shadows are set up like the showcase (200 m, 2 cascades,
// 2048 map, soft). Per configuration it logs the GPU time of each pass, the camera and shadow cluster counts, and how
// many pixels differ from the baseline image. Savings that must not change the result (instance spheres, LOD range)
// are checked for identical cluster lists. Results: docs/vg-perf/results.md and captures in docs/vg-perf/.
// Optional: VG_PERF_JUNGLE = the showcase's JungleRuins folder (VG/*.vgeo and Instances/*.bytes). The real jungle
// parts are then timed too: trees and ruins as virtual geometry, the 80,000 part instances nearest the camera (the
// showcase's cap), small alpha plants left out (the showcase draws them near only), LOD threshold 2 px as there.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using VirtualGeometry.Culling;
using VirtualGeometry.EditorTools;
using VirtualGeometry.Scale;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Diagnostics
{
    public static class VGPerfBenchmark
    {
        const int W = 1920, H = 1080, Warmup = 16, Frames = 30;
        const int Trees = 250_000, Filler = 4_750_000;
        const string OutFolder = "docs/vg-perf";
        // A pixel "differs" when a channel moves by more than this (of 255).
        const int DiffThreshold = 10;

        sealed class Config
        {
            public string Name;
            public bool Spheres, Range, Receivers, Chunks, ChainedTrees;
            public float ShadowTexels;
            public bool SameResult; // must give exactly the baseline's cluster lists
        }

        static readonly Config[] Steps =
        {
            new Config { Name = "baseline" },
            new Config { Name = "+instance spheres", Spheres = true, SameResult = true },
            new Config { Name = "+LOD range", Spheres = true, Range = true, SameResult = true },
            new Config { Name = "+shadow LOD floor", Spheres = true, Range = true, ShadowTexels = 0.5f },
            new Config { Name = "+receiver culling", Spheres = true, Range = true, ShadowTexels = 0.5f, Receivers = true },
            new Config { Name = "+shadow chunks", Spheres = true, Range = true, ShadowTexels = 0.5f, Receivers = true, Chunks = true },
            new Config { Name = "+root chain (all on)", Spheres = true, Range = true, ShadowTexels = 0.5f, Receivers = true, Chunks = true, ChainedTrees = true },
        };

        sealed class Result
        {
            public string Scene, View, Config;
            public readonly List<string> Order = new List<string>();
            public readonly Dictionary<string, double> Ms = new Dictionary<string, double>();
            public double GpuTotal, Wall;
            public int Collected;
            public uint CameraClusters, CameraSw, CameraHw, ShadowClusters, SwTriangles, HwTriangles;
            public float ShadowPressure = 1f; // largest overflow pressure of the shadow cascades (1 = lists fit, camera cut)
            public HashSet<ulong> CameraSet, ShadowSet;
            public Color32[] Image;
            public double DiffFraction, DiffMean;
        }

        static readonly List<Result> s_Results = new List<Result>();
        static int s_Failures;
        static RenderTexture s_Target;

        static void Check(bool ok, string message)
        {
            if (!ok) s_Failures++;
            Debug.Log($"{(ok ? "VG-PASS" : "VG-FAIL")} perf {message}");
        }

        public static void Run()
        {
            s_Failures = 0;
            s_Results.Clear();
            var watch = Stopwatch.StartNew();
            ShaderUtil.allowAsyncCompilation = false;
            var feature = AssetDatabase.LoadAllAssetsAtPath("Assets/Settings/VG_URP_Renderer.asset").OfType<VirtualGeometryRendererFeature>().First();
            var settings = feature.settings;
            var saved = (settings.lodRangeCulling, settings.shadowLodTexels, settings.lodThresholdPx, settings.debugView, settings.forceStubCulling, feature.castShadows);
            bool savedReceivers = settings.shadowReceiverCulling;
            var urp = UniversalRenderPipeline.asset;
            var savedUrp = (urp.shadowDistance, urp.shadowCascadeCount, urp.cascade2Split, urp.mainLightShadowmapResolution, urp.shadowDepthBias, urp.shadowNormalBias, urp.supportsSoftShadows);
            var softField = typeof(UniversalRenderPipelineAsset).GetField("m_SoftShadowsSupported", BindingFlags.Instance | BindingFlags.NonPublic);
            try
            {
                Debug.Log($"VG-INFO perf device {SystemInfo.graphicsDeviceName} ({SystemInfo.graphicsDeviceType}), {W}x{H}");
                settings.lodThresholdPx = 1f;
                settings.debugView = VGDebugView.None;
                settings.forceStubCulling = false;
                feature.castShadows = true;
                // The showcase's main light shadows (Showcase_URP.asset).
                urp.shadowDistance = 200f;
                urp.shadowCascadeCount = 2;
                urp.cascade2Split = 0.25f;
                urp.mainLightShadowmapResolution = 2048;
                urp.shadowDepthBias = 1.2f;
                urp.shadowNormalBias = 1f;
                softField?.SetValue(urp, true);
                Directory.CreateDirectory(OutFolder);
                // Opening a scene unloads unused objects: keep the target alive across the scene steps.
                s_Target = new RenderTexture(W, H, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { hideFlags = HideFlags.HideAndDontSave };
                s_Target.Create();

                Dense(settings);
                Jungle(settings);
                Forest(settings);
                WriteReport();
            }
            catch (Exception e) { Debug.LogException(e); Check(false, "benchmark threw " + e.Message); }
            finally
            {
                (settings.lodRangeCulling, settings.shadowLodTexels, settings.lodThresholdPx, settings.debugView, settings.forceStubCulling, feature.castShadows) = saved;
                settings.shadowReceiverCulling = savedReceivers;
                urp.shadowDistance = savedUrp.shadowDistance;
                urp.shadowCascadeCount = savedUrp.shadowCascadeCount;
                urp.cascade2Split = savedUrp.cascade2Split;
                urp.mainLightShadowmapResolution = savedUrp.mainLightShadowmapResolution;
                urp.shadowDepthBias = savedUrp.shadowDepthBias;
                urp.shadowNormalBias = savedUrp.shadowNormalBias;
                softField?.SetValue(urp, savedUrp.supportsSoftShadows);
                VGCullingDebug.SkipInstanceSpheres = false;
                VGCullingDebug.ShadowWholeClusters = false;
                VGScene.RemoveAllInstances();
                VGScene.EnsureGpuData();
                if (s_Target != null) UnityEngine.Object.DestroyImmediate(s_Target);
                GC.Collect();
            }
            Debug.Log($"VG-RESULT VGPerfBenchmark failures={s_Failures} ({watch.Elapsed.TotalSeconds:F0} s)");
            VGValidationExit.Exit("VGPerfBenchmark", s_Failures == 0 ? 0 : 1);
        }

        static void Apply(VGSettings settings, Config c)
        {
            VGCullingDebug.SkipInstanceSpheres = !c.Spheres;
            settings.lodRangeCulling = c.Range;
            settings.shadowLodTexels = c.ShadowTexels;
            settings.shadowReceiverCulling = c.Receivers;
            VGCullingDebug.ShadowWholeClusters = !c.Chunks;
        }

        // ---------------------------------------------------------------- scenes
        // The test scene: 1,024 instances of three dense rocks (many clusters per mesh), from above and close up.
        static void Dense(VGSettings settings)
        {
            EditorSceneManager.OpenScene("Assets/VGSamples/TestScene/VGTestScene.unity");
            var scene = UnityEngine.Object.FindAnyObjectByType<VGTestScene>();
            var camera = Camera.main;
            scene.Build();
            scene.SetVirtualGeometry(true);
            var wide = (camera.transform.position, camera.transform.rotation);
            var near = (new Vector3(1.5f, 6f, -134f), Quaternion.LookRotation(new Vector3(0f, 0.3f, -123f) - new Vector3(1.5f, 6f, -134f)));
            using (var timer = new VGGpuTimer(camera))
                foreach (var (view, pose) in new[] { ("wide", wide), ("near", near) })
                {
                    camera.transform.SetPositionAndRotation(pose.Item1, pose.Item2);
                    // The rocks are built once with the current builder, so the root chain has no separate step here.
                    foreach (var c in Steps.Where(s => !s.ChainedTrees))
                    {
                        Apply(settings, c);
                        Measure(camera, timer, "test scene rocks", view, c, c == LastWithoutChain);
                    }
                }
            VGScene.RemoveAllInstances();
            VGScene.EnsureGpuData();
        }

        // 250,000 trees and a terrain to the horizon (VGScaleValidation's far field), from 110 m up and at eye height;
        // then the same with 4.75M instances outside every view, as in the scale test.
        static void Forest(VGSettings settings)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var sun = new GameObject("VG Perf Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(50f, 30f, 0f);

            var treeMesh = VGScaleValidation.Tree();
            var oldTree = VGMeshBuilder.Build(treeMesh, VGScaleValidation.FacetedSettings(rootMinTriangles: 0));
            var newTree = VGMeshBuilder.Build(treeMesh, VGScaleValidation.FacetedSettings());
            var ground = VGMeshBuilder.Build(VGScaleValidation.GroundMesh(), VGScaleValidation.FacetedSettings());
            Debug.Log($"VG-INFO perf tree: {Describe(oldTree)} without the root chain, {Describe(newTree)} with it; terrain {Describe(ground)}");

            var rand = new System.Random(11);
            var matrices = new List<Matrix4x4>(Trees);
            for (int i = 0; i < Trees; i++)
            {
                float x = (float)(rand.NextDouble() * 10000.0 - 5000.0), z = (float)(50.0 + rand.NextDouble() * 5950.0);
                float scale = 0.8f + 0.6f * (float)rand.NextDouble();
                matrices.Add(Matrix4x4.TRS(new Vector3(x, VGScaleValidation.Ground(x, z) - 0.5f, z), Quaternion.Euler(0f, (float)rand.NextDouble() * 360f, 0f), Vector3.one * scale));
            }
            var green = new[] { VGScaleValidation.Material(new Color(0.18f, 0.42f, 0.16f)) };
            var soil = new[] { VGScaleValidation.Material(new Color(0.42f, 0.33f, 0.22f)) };
            var handles = new List<int>(Trees + 1);
            VGMeshAsset placed = null;
            void Place(VGMeshAsset tree)
            {
                if (placed == tree) return;
                foreach (var h in handles) VGScene.RemoveInstance(h);
                handles.Clear();
                foreach (var m in matrices) handles.Add(VGScene.AddInstance(tree, m, green));
                handles.Add(VGScene.AddInstance(ground, Matrix4x4.identity, soil));
                VGScene.EnsureGpuData();
                placed = tree;
            }

            var go = new GameObject("VG Perf Camera");
            var camera = go.AddComponent<Camera>();
            camera.enabled = false;
            camera.targetTexture = s_Target;
            camera.fieldOfView = 55f;
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 9000f;
            var canopyEye = new Vector3(0f, VGScaleValidation.Ground(0f, -10f) + 110f, -10f);
            var canopy = (canopyEye, Quaternion.LookRotation(new Vector3(0f, VGScaleValidation.Ground(0f, 2000f), 2000f) - canopyEye));
            var groundEye = new Vector3(3f, VGScaleValidation.Ground(3f, 400f) + 1.8f, 400f);
            var groundAt = new Vector3(40f, VGScaleValidation.Ground(40f, 900f) + 8f, 900f);
            var low = (groundEye, Quaternion.LookRotation(groundAt - groundEye));

            using (var timer = new VGGpuTimer(camera))
            {
                // Configurations in an order that swaps the 250,000 tree instances only once.
                foreach (var c in Steps)
                {
                    Apply(settings, c);
                    Place(c.ChainedTrees ? newTree : oldTree);
                    foreach (var (view, pose) in new[] { ("canopy", canopy), ("eye height", low) })
                    {
                        go.transform.SetPositionAndRotation(pose.Item1, pose.Item2);
                        Measure(camera, timer, "forest", view, c, c == Steps[Steps.Length - 1]);
                    }
                }

                // The scale test's 4.75M instances behind and below the camera: instance culling at scale.
                var filler = new List<int>(Filler);
                var fr = new System.Random(7);
                var grey = new[] { VGScaleValidation.Material(new Color(0.5f, 0.5f, 0.5f)) };
                for (int i = 0; i < Filler; i++)
                    filler.Add(VGScene.AddInstance(newTree, Matrix4x4.Translate(new Vector3(fr.Next(-3000, 3000), -2000f, -3000f - fr.Next(0, 3000))), grey));
                VGScene.EnsureGpuData();
                go.transform.SetPositionAndRotation(canopy.Item1, canopy.Item2);
                foreach (var c in new[] { Steps[0], Steps[Steps.Length - 1] })
                {
                    Apply(settings, c);
                    Place(c.ChainedTrees ? newTree : oldTree);
                    Measure(camera, timer, "forest + 4.75M off-screen instances", "canopy", c, c == Steps[Steps.Length - 1]);
                }
                foreach (var h in filler) VGScene.RemoveInstance(h);
            }
            foreach (var h in handles) VGScene.RemoveInstance(h);
            VGScene.EnsureGpuData();
            UnityEngine.Object.DestroyImmediate(go);
            UnityEngine.Object.DestroyImmediate(sun.gameObject);
        }

        // ---------------------------------------------------------------- jungle
        const int JungleCap = 80_000; // ShowcaseJungle.maxVgInstances

        sealed class JunglePartData
        {
            public string Id, VgGuid, InstancesGuid;
            public float Near, Far;
            public readonly List<Matrix4x4> Placements = new List<Matrix4x4>();
        }

        // The showcase's parts placed as ShowcaseJungle places them, from its JungleData.asset: explicit placements
        // (terrain tiles, ruins) plus the shared .inst scatter, the virtual geometry distance range of each part, and the
        // authored camera. Within a part's near distance the showcase draws URP alpha-clip meshes, not virtual geometry,
        // so those placements are left out here. Of the rest, the nearest go in up to the showcase's instance cap.
        static void Jungle(VGSettings settings)
        {
            string root = Environment.GetEnvironmentVariable("VG_PERF_JUNGLE");
            string dataPath = string.IsNullOrEmpty(root) ? null : Path.Combine(root, "JungleData.asset");
            if (dataPath == null || !File.Exists(dataPath) || !Directory.Exists(Path.Combine(root, "VG")))
            {
                Debug.Log("VG-INFO perf VG_PERF_JUNGLE not set or missing: jungle skipped");
                return;
            }
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var sun = new GameObject("VG Perf Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(50f, 30f, 0f);

            var load = Stopwatch.StartNew();
            var data = ReadJungleData(dataPath, out var authored, out float authoredFov);
            var files = new Dictionary<string, string>();
            foreach (var folder in new[] { "VG", "Instances" })
                foreach (var meta in Directory.GetFiles(Path.Combine(root, folder), "*.meta"))
                {
                    string guidLine = File.ReadLines(meta).FirstOrDefault(l => l.StartsWith("guid: "));
                    if (guidLine != null) files[guidLine.Substring(6).Trim()] = meta.Substring(0, meta.Length - 5);
                }
            var assets = new Dictionary<string, VGMeshAsset>();
            var scatter = new Dictionary<(string, bool), List<Matrix4x4>>();
            var always = new List<(VGMeshAsset mesh, VGMaterial[] mats, Matrix4x4 m)>();
            var ranged = new List<(VGMeshAsset mesh, VGMaterial[] mats, float near, float far, List<Matrix4x4> m)>();
            var leaf = new[] { VGScaleValidation.Material(new Color(0.20f, 0.38f, 0.14f)) };
            var bark = new[] { VGScaleValidation.Material(new Color(0.36f, 0.29f, 0.22f)) };
            var stone = new[] { VGScaleValidation.Material(new Color(0.48f, 0.46f, 0.42f)) };
            Vector3? pyramidCentre = null;
            float pyramidHeight = 10f;
            long placements = 0;
            foreach (var part in data)
            {
                if (part.Far < 0f || part.VgGuid == null || !files.TryGetValue(part.VgGuid, out var vgPath)) continue;
                if (!assets.TryGetValue(vgPath, out var asset))
                {
                    try { asset = ReadVgeo(vgPath); }
                    catch (Exception e) { Debug.Log($"VG-INFO perf {Path.GetFileName(vgPath)}: not read ({e.Message})"); continue; }
                    asset.SortClustersForCulling();
                    assets[vgPath] = asset;
                }
                bool obj = part.Id.StartsWith("obj__");
                var mats = Repeat(part.Id.EndsWith("/alpha") ? leaf : obj ? stone : bark, asset.materialSlotCount);
                // ShowcaseJungle.ScatterFor: a plant turned over or onto its side is left out; moss and ruins keep theirs.
                bool keepTurned = obj || part.Id.StartsWith("Moss");
                var matrices = new List<Matrix4x4>(part.Placements.Where(m => keepTurned || Upright(m)));
                if (part.InstancesGuid != null && files.TryGetValue(part.InstancesGuid, out var instPath))
                {
                    if (!scatter.TryGetValue((instPath, keepTurned), out var list))
                        scatter[(instPath, keepTurned)] = list = ReadInstances(instPath).Where(m => keepTurned || Upright(m)).ToList();
                    if (matrices.Count == 0) matrices = list; else matrices.AddRange(list);
                }
                placements += matrices.Count;
                if (part.Id.StartsWith("obj__Pyramid") && pyramidCentre == null && part.Placements.Count > 0)
                {
                    pyramidCentre = part.Placements[0].MultiplyPoint(asset.bounds.center);
                    pyramidHeight = asset.bounds.extents.y * part.Placements[0].lossyScale.y;
                }
                if (part.Far == 0f && part.Near <= 0f) foreach (var m in matrices) always.Add((asset, mats, m));
                else ranged.Add((asset, mats, part.Near, part.Far, matrices));
            }
            long clusters = assets.Values.Sum(a => (long)a.clusters.Length);
            Debug.Log($"VG-INFO perf jungle: {data.Count} parts, {assets.Count} meshes, {placements:N0} placements ({always.Count:N0} always drawn), " +
                $"{clusters:N0} clusters, read in {load.Elapsed.TotalSeconds:F1} s");
            if (assets.Count == 0) { Debug.Log("VG-INFO perf jungle: nothing to draw, skipped"); return; }
            Vector3 centre = pyramidCentre ?? (Vector3)authored.GetColumn(3);

            var go = new GameObject("VG Perf Camera");
            var camera = go.AddComponent<Camera>();
            camera.enabled = false;
            camera.targetTexture = s_Target;
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 9000f;
            // ShowcaseJungleBuilder.PlaceAtBlenderCamera: forward is -Y and up is Z of the authored matrix.
            Vector3 authoredEye = authored.GetColumn(3);
            var views = new[]
            {
                ("authored camera", authoredEye, Quaternion.LookRotation(-(Vector3)authored.GetColumn(1), authored.GetColumn(2)), authoredFov),
                ("pyramid", centre + new Vector3(-60f, pyramidHeight + 15f, -90f), Look(centre + new Vector3(-60f, pyramidHeight + 15f, -90f), centre + new Vector3(0f, pyramidHeight * 0.5f, 0f)), 55f),
                ("aerial", centre + new Vector3(0f, pyramidHeight + 140f, -420f), Look(centre + new Vector3(0f, pyramidHeight + 140f, -420f), centre + new Vector3(0f, 0f, 200f)), 55f),
            };
            float savedThreshold = settings.lodThresholdPx;
            settings.lodThresholdPx = 2f; // ShowcaseJungle.vgLodThresholdPx
            var handles = new List<int>(JungleCap + always.Count);
            try
            {
                using var timer = new VGGpuTimer(camera);
                foreach (var (view, eye, rotation, fov) in views)
                {
                    go.transform.SetPositionAndRotation(eye, rotation);
                    camera.fieldOfView = fov;
                    var candidates = new List<(float d, int part, int index)>();
                    for (int p = 0; p < ranged.Count; p++)
                    {
                        var r = ranged[p];
                        float near2 = r.near * r.near, far2 = r.far > 0f ? r.far * r.far : float.MaxValue;
                        for (int i = 0; i < r.m.Count; i++)
                        {
                            float d2 = ((Vector3)r.m[i].GetColumn(3) - eye).sqrMagnitude;
                            if (d2 >= near2 && d2 < far2) candidates.Add((d2, p, i));
                        }
                    }
                    candidates.Sort((a, b) => a.d.CompareTo(b.d));
                    foreach (var h in handles) VGScene.RemoveInstance(h);
                    handles.Clear();
                    foreach (var a in always) handles.Add(VGScene.AddInstance(a.mesh, a.m, a.mats));
                    int take = Math.Max(0, Math.Min(JungleCap - always.Count, candidates.Count));
                    for (int k = 0; k < take; k++)
                    {
                        var c = candidates[k];
                        handles.Add(VGScene.AddInstance(ranged[c.part].mesh, ranged[c.part].m[c.index], ranged[c.part].mats));
                    }
                    VGScene.EnsureGpuData();
                    float reach = take > 0 ? Mathf.Sqrt(candidates[take - 1].d) : 0f;
                    Debug.Log($"VG-INFO perf jungle {view}: {handles.Count:N0} instances ({always.Count:N0} always drawn, {take:N0} of {candidates.Count:N0} in range, out to {reach:F0} m), {VGScene.ClusterCount:N0} scene clusters");
                    foreach (var c in Steps.Where(s => !s.ChainedTrees))
                    {
                        Apply(settings, c);
                        Measure(camera, timer, "jungle (showcase parts)", view, c, c == LastWithoutChain);
                    }
                }
            }
            finally
            {
                settings.lodThresholdPx = savedThreshold;
                foreach (var h in handles) VGScene.RemoveInstance(h);
                VGScene.EnsureGpuData();
                foreach (var a in assets.Values) UnityEngine.Object.DestroyImmediate(a);
                UnityEngine.Object.DestroyImmediate(go);
                UnityEngine.Object.DestroyImmediate(sun.gameObject);
            }
        }

        static Quaternion Look(Vector3 from, Vector3 to) => Quaternion.LookRotation(to - from);

        static bool Upright(Matrix4x4 m)
        {
            var up = m.MultiplyVector(Vector3.up);
            return up.y >= 0.2f * up.magnitude;
        }

        // ShowcaseJungleData, read as YAML text: per part its id, the GUIDs of its .vgeo and .inst files, its explicit
        // placements (e00..e33, row by row) and distance range; then the authored camera and its vertical field of view.
        static List<JunglePartData> ReadJungleData(string path, out Matrix4x4 camera, out float fov)
        {
            var parts = new List<JunglePartData>();
            camera = Matrix4x4.identity;
            fov = 40f;
            JunglePartData part = null;
            float[] e = null;
            int filled = 0;
            bool inCamera = false, inPlacement = false;
            foreach (var raw in File.ReadLines(path))
            {
                string t = raw.Trim();
                if (t.StartsWith("- id: ")) { part = new JunglePartData { Id = t.Substring(6) }; parts.Add(part); inPlacement = false; continue; }
                if (t == "blenderCamera:") { part = null; inCamera = true; e = new float[16]; filled = 0; continue; }
                if (t.StartsWith("blenderCameraFov: ")) { fov = ParseFloat(t.Substring(18)); continue; }
                bool element = t.Length > 5 && t[0] == 'e' && t[3] == ':';
                if (inCamera && element)
                {
                    e[filled++] = ParseFloat(t.Substring(5));
                    if (filled == 16) { camera = ToMatrix(e); inCamera = false; }
                    continue;
                }
                if (part == null) continue;
                if (t.StartsWith("- e00: ")) { inPlacement = true; e = new float[16]; e[0] = ParseFloat(t.Substring(7)); filled = 1; }
                else if (inPlacement && element)
                {
                    e[filled++] = ParseFloat(t.Substring(5));
                    if (filled == 16) { part.Placements.Add(ToMatrix(e)); inPlacement = false; }
                }
                else if (t.StartsWith("vg: ")) part.VgGuid = GuidOf(t);
                else if (t.StartsWith("instances: ")) part.InstancesGuid = GuidOf(t);
                else if (t.StartsWith("nearDistance: ")) part.Near = ParseFloat(t.Substring(14));
                else if (t.StartsWith("farDistance: ")) part.Far = ParseFloat(t.Substring(13));
            }
            return parts;
        }

        static float ParseFloat(string s) => float.Parse(s.Trim(), System.Globalization.CultureInfo.InvariantCulture);

        static string GuidOf(string line)
        {
            int at = line.IndexOf("guid: ", StringComparison.Ordinal);
            if (at < 0) return null;
            int end = line.IndexOf(',', at);
            return line.Substring(at + 6, (end < 0 ? line.Length : end) - at - 6).Trim();
        }

        static Matrix4x4 ToMatrix(float[] e)
        {
            var m = new Matrix4x4();
            for (int i = 0; i < 16; i++) m[i / 4, i % 4] = e[i];
            return m;
        }

        static VGMaterial[] Repeat(VGMaterial[] m, int slots) => Enumerable.Repeat(m[0], Math.Max(1, slots)).ToArray();

        // The .vgeo layout of VGMeshFile (version 1), read without the importer: the files live in another project.
        static VGMeshAsset ReadVgeo(string path)
        {
            using var r = new BinaryReader(File.OpenRead(path));
            if (r.ReadUInt32() != 0x4F454756) throw new InvalidDataException("not a .vgeo file");
            int version = r.ReadInt32(), contract = r.ReadInt32();
            if (version != 1 || contract != VGConstants.ContractVersion) throw new InvalidDataException($"version {version}/{contract}");
            var a = ScriptableObject.CreateInstance<VGMeshAsset>();
            a.hideFlags = HideFlags.HideAndDontSave; // destroyed at the end of the jungle step
            a.name = Path.GetFileNameWithoutExtension(path);
            a.formatVersion = r.ReadInt32();
            var center = new Vector3(r.ReadSingle(), r.ReadSingle(), r.ReadSingle());
            var extents = new Vector3(r.ReadSingle(), r.ReadSingle(), r.ReadSingle());
            a.bounds = new Bounds(center, extents * 2f);
            a.lodLevelCount = r.ReadInt32();
            a.materialSlotCount = r.ReadInt32();
            a.SourceTriangleCount = r.ReadInt32();
            r.ReadString(); r.ReadInt64();
            int nc = r.ReadInt32(), nv = r.ReadInt32(), nt = r.ReadInt32();
            a.clusters = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, VGCluster>(r.ReadBytes(nc * VGLayout.ClusterStride)).ToArray();
            a.vertices = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, VGVertex>(r.ReadBytes(nv * VGLayout.VertexStride)).ToArray();
            a.triangles = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, uint>(r.ReadBytes(nt * 4)).ToArray();
            return a;
        }

        // The showcase's .inst rows (ShowcaseJungle.ReadInstances): an int count at byte 8, then 3x4 floats per instance.
        static List<Matrix4x4> ReadInstances(string path)
        {
            var bytes = File.ReadAllBytes(path);
            var list = new List<Matrix4x4>();
            if (bytes.Length < 12) return list;
            int count = BitConverter.ToInt32(bytes, 8);
            var f = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, float>(bytes.AsSpan(12, count * 48));
            list.Capacity = count;
            for (int i = 0; i < count; i++)
            {
                int o = i * 12;
                var m = new Matrix4x4
                {
                    m00 = f[o], m01 = f[o + 1], m02 = f[o + 2], m03 = f[o + 3],
                    m10 = f[o + 4], m11 = f[o + 5], m12 = f[o + 6], m13 = f[o + 7],
                    m20 = f[o + 8], m21 = f[o + 9], m22 = f[o + 10], m23 = f[o + 11],
                    m33 = 1f,
                };
                list.Add(m);
            }
            return list;
        }

        static string Describe(VGMeshAsset a)
        {
            int roots = 0, rootTriangles = 0;
            foreach (var c in a.clusters)
                if (c.parentLodError >= VGConstants.InfiniteError) { roots++; rootTriangles += c.TriangleCount; }
            return $"{a.SourceTriangleCount:N0} triangles, {a.clusters.Length} clusters, {a.lodLevelCount} levels, {roots} root(s) of {rootTriangles} triangles";
        }

        // ---------------------------------------------------------------- measuring
        static void Frame(Camera camera)
        {
            VGCullingDebug.LastView = null;
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = s_Target });
            AsyncGPUReadback.Request(s_Target, 0, 0, 1, 0, 1, 0, 1).WaitForCompletion(); // one pixel: wait for the GPU
            AsyncGPUReadback.WaitAllRequests(); // overflow feedback and raster stats callbacks
        }

        static readonly Config LastWithoutChain = Steps[Steps.Length - 2];

        static void Measure(Camera camera, VGGpuTimer timer, string scene, string view, Config c, bool last = false)
        {
            for (int i = 0; i < Warmup; i++) Frame(camera); // HZB history, list growth and overflow pressure settle
            var r = new Result { Scene = scene, View = view, Config = c.Name };
            var watch = Stopwatch.StartNew();
            for (int i = 0; i < Frames; i++)
            {
                Frame(camera);
                if (timer.Collect(r.Order, r.Ms)) r.Collected++;
            }
            r.Wall = watch.Elapsed.TotalMilliseconds / Frames;
            foreach (var label in r.Order)
            {
                r.Ms[label] /= Mathf.Max(1, r.Collected);
                r.GpuTotal += r.Ms[label];
            }

            // Lists and image of one more frame.
            Frame(camera);
            var cam = VGCullingDebug.LastView;
            if (cam != null)
            {
                var counters = new uint[VGConstants.CounterWordCount];
                cam.Counters.GetData(counters);
                r.CameraSw = counters[VGConstants.CntSwTotal];
                r.CameraHw = counters[VGConstants.CntHwTotal];
                r.CameraClusters = r.CameraSw + r.CameraHw;
                r.CameraSet = new HashSet<ulong>();
                ReadList(cam.SwClusters, r.CameraSw, r.CameraSet, 0);
                ReadList(cam.HwClusters, r.CameraHw, r.CameraSet, 0);
            }
            r.ShadowSet = new HashSet<ulong>();
            for (int k = 0; k < Raster.VGShadowPass.LastCascadeViews.Count; k++)
            {
                var v = Raster.VGShadowPass.LastCascadeViews[k];
                var counters = new uint[VGConstants.CounterWordCount];
                v.Counters.GetData(counters);
                r.ShadowPressure = Mathf.Max(r.ShadowPressure, BitConverter.Int32BitsToSingle((int)counters[PressureWord]));
                ReadList(v.HwClusters, counters[VGConstants.CntHwTotal], r.ShadowSet, (ulong)k << 62);
            }
            r.ShadowClusters = (uint)r.ShadowSet.Count; // clusters, not hardware entries (chunked views have several per cluster)
            var stats = Raster.VGGpuRaster.Stats;
            r.SwTriangles = stats.SwTriangles;
            r.HwTriangles = stats.HwTriangles;
            r.Image = ReadImage();

            var baseline = s_Results.FirstOrDefault(b => b.Scene == scene && b.View == view && b.Config == Steps[0].Name);
            if (baseline != null)
            {
                (r.DiffFraction, r.DiffMean) = Diff(baseline.Image, r.Image);
                if (c.SameResult)
                    Check(r.CameraSet.SetEquals(baseline.CameraSet) && r.ShadowSet.SetEquals(baseline.ShadowSet),
                        $"{scene} {view} {c.Name}: same clusters as the baseline: camera {r.CameraSet.Count:N0} vs {baseline.CameraSet.Count:N0}, shadow {r.ShadowSet.Count:N0} vs {baseline.ShadowSet.Count:N0}");
            }
            // Receiver culling only drops casters whose shadow cannot reach the view: a subset of the step before, same image.
            // Chunked shadow draws draw the same clusters in smaller pieces: the same set, same image.
            int at = Array.IndexOf(Steps, c);
            bool receiverStep = at > 0 && c.Receivers && !Steps[at - 1].Receivers;
            bool chunkStep = at > 0 && c.Chunks && !Steps[at - 1].Chunks;
            var before = receiverStep || chunkStep
                ? s_Results.FirstOrDefault(b => b.Scene == scene && b.View == view && b.Config == Steps[at - 1].Name) : null;
            if (before != null && (before.ShadowPressure > 1.001f || r.ShadowPressure > 1.001f))
            {
                // A full cascade list coarsens that cascade's LOD by its pressure, which differs between the two runs.
                var (fraction, mean) = Diff(before.Image, r.Image);
                Debug.Log($"VG-INFO perf {scene} {view} {c.Name}: shadow lists under overflow pressure ({before.ShadowPressure:F2} before, {r.ShadowPressure:F2} now), " +
                    $"so the cuts differ; shadow clusters {r.ShadowSet.Count:N0} of {before.ShadowSet.Count:N0}, pixels differing from {before.Config} {fraction:P4}");
            }
            else if (before != null)
            {
                var (fraction, mean) = Diff(before.Image, r.Image);
                bool setOk = receiverStep ? r.ShadowSet.IsSubsetOf(before.ShadowSet) : r.ShadowSet.SetEquals(before.ShadowSet);
                Check(setOk && fraction <= 1e-5,
                    $"{scene} {view} {c.Name}: shadow clusters {r.ShadowSet.Count:N0} of {before.ShadowSet.Count:N0} ({(receiverStep ? "a subset" : "the same set")}: {setOk}), " +
                    $"pixels differing from {before.Config} {fraction:P4} (mean |d| {mean:F4}/255)");
            }
            if (c == Steps[0] || last) Capture($"{Slug(scene)}_{Slug(view)}_{(c == Steps[0] ? "before" : "after")}", r.Image);
            if (baseline != null && last) CaptureDiff($"{Slug(scene)}_{Slug(view)}_diff_x8", baseline.Image, r.Image);

            Check(r.Collected == Frames && r.GpuTotal > 0.05, $"{scene} {view} {c.Name}: {r.Collected}/{Frames} frames timed");
            foreach (var label in r.Order) Debug.Log($"VG-PERF {scene} | {view} | {c.Name} | {label} | {r.Ms[label]:F3} ms");
            Debug.Log($"VG-INFO perf {scene} | {view} | {c.Name}: GPU {r.GpuTotal:F2} ms (synchronized wall {r.Wall:F2} ms); camera clusters {r.CameraClusters:N0} " +
                $"(SW {r.CameraSw:N0}, HW {r.CameraHw:N0}), triangles SW {r.SwTriangles:N0} HW {r.HwTriangles:N0}; shadow clusters {r.ShadowClusters:N0} (pressure {r.ShadowPressure:F2}); " +
                $"pixels differing from baseline {r.DiffFraction:P3} (mean |d| {r.DiffMean:F3}/255)");
            s_Results.Add(r);
        }

        const int PressureWord = 14; // VGCull.compute CNT_PRESSURE: asuint(overflow pressure), 0 reads as 1

        static void ReadList(GraphicsBuffer buffer, uint count, HashSet<ulong> into, ulong tag)
        {
            if (count == 0) return;
            var data = new VGVisibleCluster[count];
            buffer.GetData(data, 0, 0, (int)count);
            uint instanceMask = (1u << VGConstants.HwChunkShift) - 1u; // chunked entries carry their chunk in the top bits
            foreach (var v in data) into.Add(tag | (ulong)(v.instanceIndex & instanceMask) << 32 | v.clusterIndex);
        }

        static Color32[] ReadImage()
        {
            var previous = RenderTexture.active;
            RenderTexture.active = s_Target;
            var tex = new Texture2D(W, H, TextureFormat.RGBA32, false);
            tex.ReadPixels(new Rect(0, 0, W, H), 0, 0);
            tex.Apply();
            RenderTexture.active = previous;
            var pixels = tex.GetPixels32();
            UnityEngine.Object.DestroyImmediate(tex);
            return pixels;
        }

        static (double fraction, double mean) Diff(Color32[] a, Color32[] b)
        {
            long differ = 0;
            double sum = 0;
            for (int i = 0; i < a.Length; i++)
            {
                int dr = Math.Abs(a[i].r - b[i].r), dg = Math.Abs(a[i].g - b[i].g), db = Math.Abs(a[i].b - b[i].b);
                if (Math.Max(dr, Math.Max(dg, db)) > DiffThreshold) differ++;
                sum += (dr + dg + db) / 3.0;
            }
            return ((double)differ / a.Length, sum / a.Length);
        }

        static void Capture(string name, Color32[] pixels)
        {
            var tex = new Texture2D(W, H, TextureFormat.RGBA32, false);
            tex.SetPixels32(pixels);
            tex.Apply();
            File.WriteAllBytes(Path.Combine(OutFolder, name + ".jpg"), tex.EncodeToJPG(88));
            UnityEngine.Object.DestroyImmediate(tex);
        }

        // |after - before| x 8, so that differences of a few levels are visible.
        static void CaptureDiff(string name, Color32[] a, Color32[] b)
        {
            var d = new Color32[a.Length];
            for (int i = 0; i < a.Length; i++)
                d[i] = new Color32((byte)Math.Min(255, 8 * Math.Abs(a[i].r - b[i].r)), (byte)Math.Min(255, 8 * Math.Abs(a[i].g - b[i].g)),
                                   (byte)Math.Min(255, 8 * Math.Abs(a[i].b - b[i].b)), 255);
            Capture(name, d);
        }

        static string Slug(string s) => System.Text.RegularExpressions.Regex.Replace(s.ToLowerInvariant(), "[^a-z0-9]+", "_").Trim('_');

        // ---------------------------------------------------------------- report
        static void WriteReport()
        {
            var sb = new StringBuilder();
            sb.AppendLine("# Virtual geometry GPU time, before and after (item 96)");
            sb.AppendLine();
            sb.AppendLine($"Written by `VGPerfBenchmark` on {SystemInfo.graphicsDeviceName} ({SystemInfo.graphicsDeviceType}), {W}x{H}, editor batch mode, " +
                          $"Vulkan timestamps averaged over {Frames} frames after {Warmup} warm-up frames. Shadows as in the showcase: 200 m, 2 cascades, 2048 map, soft. " +
                          $"\"differ\" = pixels with a channel more than {DiffThreshold}/255 away from the baseline image.");
            foreach (var group in s_Results.GroupBy(r => (r.Scene, r.View)))
            {
                var runs = group.ToList();
                var labels = new List<string>();
                foreach (var r in runs) foreach (var l in r.Order) if (!labels.Contains(l)) labels.Add(l);
                sb.AppendLine();
                sb.AppendLine($"## {group.Key.Scene}, {group.Key.View}");
                sb.AppendLine();
                sb.AppendLine("| pass (ms) | " + string.Join(" | ", runs.Select(r => r.Config)) + " |");
                sb.AppendLine("|---|" + string.Concat(runs.Select(_ => "---:|")));
                foreach (var l in labels)
                    sb.AppendLine($"| {l} | " + string.Join(" | ", runs.Select(r => r.Ms.TryGetValue(l, out double v) ? v.ToString("F3") : "-")) + " |");
                sb.AppendLine("| **GPU total** | " + string.Join(" | ", runs.Select(r => $"**{r.GpuTotal:F2}**")) + " |");
                sb.AppendLine("| synchronized wall | " + string.Join(" | ", runs.Select(r => r.Wall.ToString("F2"))) + " |");
                sb.AppendLine("| camera clusters | " + string.Join(" | ", runs.Select(r => r.CameraClusters.ToString("N0"))) + " |");
                sb.AppendLine("| camera triangles | " + string.Join(" | ", runs.Select(r => (r.SwTriangles + r.HwTriangles).ToString("N0"))) + " |");
                sb.AppendLine("| shadow clusters | " + string.Join(" | ", runs.Select(r => r.ShadowClusters.ToString("N0"))) + " |");
                sb.AppendLine("| pixels that differ | " + string.Join(" | ", runs.Select(r => r.DiffFraction.ToString("P3"))) + " |");
            }
            File.WriteAllText(Path.Combine(OutFolder, "results.md"), sb.ToString());
            Debug.Log($"VG-INFO perf report {Path.GetFullPath(Path.Combine(OutFolder, "results.md"))}");
        }
    }
}
