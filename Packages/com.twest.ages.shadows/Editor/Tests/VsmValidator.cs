// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance (docs/systems/vsm/DESIGN.md section 11). Graphics on.
//   -executeMethod Ages.Shadows.Editor.Tests.VsmValidator.Run
// Items that need the page pipeline (track B) or the raster backends (track D)
// report AGES-SKIP until those are merged.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using Ages.EditorTools;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Rendering;
using UnityEditor.SceneManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;
using VirtualGeometry;

namespace Ages.Shadows.Editor.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VsmValidator
    {
        const int Width = 960, Height = 540;
        const string Package = "com.twest.ages.shadows";

        static AgesReport s_Report;
        static Camera s_Camera;
        static RenderTexture s_Target;
        static AgesShadowSettings s_Settings;

        public static void Run()
        {
            int failures = Execute();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Only the player-build shader variant check.</summary>
        public static void RunBuildCheck()
        {
            s_Report = new AgesReport();
            Section("build", BuildVariants);
            if (Application.isBatchMode) EditorApplication.Exit(s_Report.Failures == 0 ? 0 : 1);
        }

        /// <summary>The checks and the editor window screenshots in one Unity run (-force-vulkan).</summary>
        public static void RunWithCaptures()
        {
            Execute();
            AgesWindowCapture.CaptureDocs(); // enters Play mode and exits by itself; read the AGES- lines
        }

        /// <summary>Every check without exiting (for a combined run); returns the failure count.</summary>
        public static int Execute()
        {
            s_Report = new AgesReport();
            var startPipelines = new AgesPipelineSnapshot();
            string startDisk = PipelineLinesOnDisk();
            Section("spike.c0", () => VsmSpikeC0.Execute(s_Report));
            Section("compile", Compile);
            Section("layouts", Layouts);
            Section("scene", Scene);
            Section("frames", Frames);
            Section("editor", EditorTools);
            Section("build", BuildVariants);
            Section("gamecamera", () => VsmGameCameraCheck.Execute(s_Report));
            Section("rig", RigRestoresPipelines);
            Section("rig", () =>
            {
                string diff = startPipelines.Differences();
                string disk = PipelineLinesOnDisk();
                s_Report.Check("rig.settings-intact", diff == null && disk == startDisk,
                    diff ?? (disk == startDisk ? "every quality level and the Graphics default keep their pipeline through the run"
                                               : $"settings files changed: {disk} (was {startDisk})"));
            });
            Debug.Log($"[ages] VSM validator: {s_Report.Failures} failures");
            return s_Report.Failures;
        }

        // The pipeline references as the settings files hold them.
        static string PipelineLinesOnDisk()
        {
            var lines = new List<string>();
            foreach (var path in new[] { "ProjectSettings/QualitySettings.asset", "ProjectSettings/GraphicsSettings.asset" })
                if (File.Exists(path))
                    foreach (var line in File.ReadAllLines(path))
                        if (line.Contains("ustomRenderPipeline:")) lines.Add(line.Trim());
            return string.Join(" | ", lines);
        }

        // A test pipeline that is saved into the settings (on the current level and on another one)
        // must leave every level and the Graphics default as they were, in memory and on disk.
        static void RigRestoresPipelines()
        {
            AssetDatabase.SaveAssets();
            var before = new AgesPipelineSnapshot();
            string disk = PipelineLinesOnDisk();
            using (var pipeline = new AgesTestPipeline())
            {
                int other = QualitySettings.count > 1 ? (QualitySettings.GetQualityLevel() + 1) % QualitySettings.count : -1;
                var quality = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/QualitySettings.asset");
                if (other >= 0 && quality.Length > 0)
                {
                    var so = new SerializedObject(quality[0]);
                    so.FindProperty("m_QualitySettings").GetArrayElementAtIndex(other)
                      .FindPropertyRelative("customRenderPipeline").objectReferenceValue = pipeline.Asset;
                    so.ApplyModifiedPropertiesWithoutUndo();
                }
                EditorUtility.SetDirty(quality[0]);
                EditorUtility.SetDirty(GraphicsSettings.GetGraphicsSettings());
                AssetDatabase.SaveAssets(); // what a build or a scene save does during a test
            }
            string diff = before.Differences();
            string after = PipelineLinesOnDisk();
            s_Report.Check("rig.restores-pipelines", diff == null && after == disk,
                diff ?? (after == disk ? $"{QualitySettings.count} quality levels and the Graphics default restored, settings files unchanged"
                                       : $"settings files changed: {after} (was {disk})"));
        }

        static void Section(string name, Action action)
        {
            try { action(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                s_Report.Check(name, false, e.Message);
            }
        }

        static void Compile()
        {
            string log = Application.consoleLogPath;
            var warnings = new List<string>();
            if (File.Exists(log))
                using (var stream = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                using (var reader = new StreamReader(stream))
                    for (string line; (line = reader.ReadLine()) != null;)
                        // Compiler and analyzer warnings (CS, UAC, UAL) of assemblies built in this session.
                        if (line.Contains("): warning ") && line.Contains("Packages/" + Package) && !warnings.Contains(line))
                            warnings.Add(line);
            s_Report.Check("compile", warnings.Count == 0, warnings.Count == 0
                ? "Ages.Shadows assemblies compile without warnings"
                : $"{warnings.Count} warnings, first: {warnings[0]}");
        }

        static void Layouts()
        {
            s_Report.Check("layouts.gpu_records", AgesVsmConstants.CheckGpuRecordLayouts(), "GPU record sizes match AgesVsmGpu.hlsl");
            var result = BindingLayoutCheck.Check();
            var mine = result.Problems.Where(p => p.IndexOf("vsm", StringComparison.OrdinalIgnoreCase) >= 0).ToList();
            s_Report.Check("layouts.bindings", mine.Count == 0, mine.Count == 0 ? $"{result.Structs} structs checked against C" : string.Join("; ", mine));
            var hlsl = File.ReadAllText($"Packages/{Package}/Shaders/Contract/AgesVsmGpu.hlsl");
            var m = Regex.Match(hlsl, @"#define\s+AGES_VSM_GPU_FORMAT\s+(\d+)");
            long native = Query("gpu_format");
            s_Report.Check("layouts.gpu_format", m.Success && long.Parse(m.Groups[1].Value) == native && native == AgesVsmConstants.GpuFormat,
                $"native {native}, shaders {(m.Success ? m.Groups[1].Value : "?")}, C# {AgesVsmConstants.GpuFormat}");
        }

        static unsafe long Query(string key)
        {
            var handle = Vsm.Open();
            long value;
            fixed (byte* k = AgesCore.Utf8(key))
                AgesCore.Check(handle.Desc->query(handle.Context, k, &value), "query");
            return value;
        }

        static void Scene()
        {
            if (!File.Exists(VsmSampleScene.ScenePath)) VsmSampleScene.Build();
            EditorSceneManager.OpenScene(VsmSampleScene.ScenePath);
            s_Camera = GameObject.Find(VsmSampleScene.MainCamera).GetComponent<Camera>();
            s_Report.Check("scene", s_Camera != null && GameObject.Find(VsmSampleScene.Sun).GetComponent<AgesShadowLight>() != null,
                VsmSampleScene.ScenePath);
        }

        // ---- frames ----------------------------------------------------------

        static void Render(int frames = 1)
        {
            for (int i = 0; i < frames; i++)
            {
                AgesTestRender.Frame(s_Camera, s_Target);
                AsyncGPUReadback.WaitAllRequests();
            }
        }

        static AgesShadowWorld World => AgesShadowWorld.Active;
        static AgesShadowFrameDriver Driver => AgesShadowWorld.Active.Driver;

        static void Frames()
        {
            if (s_Camera == null) { s_Report.Check("frames", false, "no test scene"); return; }
            var pipeline = AgesVsmPipelines.CreatePagePipeline();
            bool hasPipeline = pipeline != null && pipeline.IsSupported;
            pipeline?.Dispose();
            var found = AgesVsmBackends.CreateCasterBackends();
            bool hasClusters = found.Any(b => b.GetType().FullName.Contains("Cluster"));
            bool hasMeshes = found.Any(b => b.GetType().FullName.EndsWith("AgesVsmMeshCasters"));
            foreach (var b in found) b.Dispose();

            s_Settings = ScriptableObject.CreateInstance<AgesShadowSettings>();
            s_Settings.framesStaticThreshold = 5;
            var feature = ScriptableObject.CreateInstance<AgesShadowsRendererFeature>();
            feature.settings = s_Settings;
            var vg = ScriptableObject.CreateInstance<VirtualGeometryRendererFeature>();
            vg.castShadows = !hasPipeline; // as Set Up Scene does: clusters cast through the cluster backend
            s_Target = new RenderTexture(Width, Height, 32, RenderTextureFormat.ARGB32);
            s_Target.Create();
            // Render requests take the target's aspect but WorldToViewportPoint doesn't, so pin it to the target's.
            s_Camera.aspect = (float)Width / Height;

            // Without the mesh backend the test casters stand in for renderers.
            AgesShadowWorld.Shutdown();
            AgesShadowWorld.BackendFactory = () =>
            {
                var list = AgesVsmBackends.CreateCasterBackends().ToList();
                if (!hasMeshes) list.Add(new AgesTestCasters());
                return list.ToArray();
            };
            try
            {
                using (new AgesTestPipeline(vg, feature))
                {
                    Section("frames.native", () => NativeFrames(hasMeshes));
                    Section("hotswap", () => HotSwapKeepsCache(hasPipeline));
                    Section("frames.gpu", () => GpuFrames(hasPipeline, hasClusters, hasMeshes));
                    Section("debugger", DebuggerChecks);
                    Section("local", () => LocalLights(hasPipeline));
                }
            }
            finally
            {
                AgesShadowsRendererFeature.DebugViewOverride = null;
                AgesShadowWorld.Shutdown();
                AgesShadowWorld.BackendFactory = null;
                UnityEngine.Object.DestroyImmediate(feature);
                UnityEngine.Object.DestroyImmediate(vg);
                s_Target.Release();
            }
        }

        static void NativeFrames(bool realMeshes)
        {
            Render(2);
            if (!s_Report.Check("frames.run", World != null && Driver.LastInfo.pair_count == 1 && Driver.LastVsmId >= 0,
                    World == null ? "the feature never created a world" : $"vsm id {Driver.LastVsmId}, {Driver.LastInfo.raster_view_count} raster views"))
                return;
            s_Report.Check("frames.clipmap", Driver.LastInfo.num_shadow_map_slots > 0 && Driver.LastResources.pool_slices == 2,
                $"{Driver.LastInfo.num_full_shadow_maps} full maps, pool {Driver.LastResources.pool_width}x{Driver.LastResources.pool_height}x{Driver.LastResources.pool_slices}");
            // With real backends (track D) the test casters are not installed; the registry is checked either way.
            s_Report.Check("frames.casters", World.Registry.CasterCount >= 4 && (realMeshes || AgesTestCasters.Last.Count >= 4),
                $"{World.Registry.CasterCount} casters registered by {(realMeshes ? "the real backends" : "the test backend")}");
            var spinner = GameObject.Find(VsmSampleScene.Spinner).transform;
            var cube = GameObject.Find(VsmSampleScene.Ground).GetComponent<Renderer>();

            // Quiet casters turn static after the threshold: no more invalidations.
            var skinned = GameObject.Find(VsmSampleScene.Skinned);
            skinned.SetActive(false);
            Render(12);
            var quiet = World.Stats();
            s_Report.Check("frames.static", quiet.dynamic_caster_count == 0 && Driver.LastPreItems == 0 && Driver.LastPostItems == 0,
                $"{quiet.dynamic_caster_count} dynamic, {Driver.LastPreItems}+{Driver.LastPostItems} invalidation items after 12 still frames");

            spinner.Rotate(0, 30, 0);
            Render();
            var moved = World.Stats();
            s_Report.Check("frames.moved", Driver.LastPreItems > 0 && Driver.LastPostItems > 0 && moved.dynamic_caster_count == 1,
                $"{Driver.LastPreItems} before and {Driver.LastPostItems} after upload, {moved.dynamic_caster_count} dynamic");

            int before = World.Registry.CasterCount;
            var gone = GameObject.Find(VsmSampleScene.StaticCube);
            gone.SetActive(false);
            Render();
            s_Report.Check("frames.removed", World.Registry.CasterCount == before - 1 && Driver.LastPreItems > 0,
                $"{before} -> {World.Registry.CasterCount} casters, {Driver.LastPreItems} items before upload");
            gone.SetActive(true);
            skinned.SetActive(true);
            Render(2);
        }

        static void HotSwapKeepsCache(bool hasPipeline)
        {
            if (World == null) { s_Report.Check("hotswap", false, "no world"); return; }
            var skinned = GameObject.Find(VsmSampleScene.Skinned); // held: Find skips inactive objects
            skinned.SetActive(false);
            Render(12);
            var handle = World.Handle;
            uint generation = handle.Generation;
            uint resources = Driver.LastResources.generation;
            byte[] before = handle.SaveState();
            var record = HotSwap.Swap(Vsm.Name);
            if (!s_Report.Check("hotswap.swap", record != null && record.Succeeded && handle.Generation == generation + 1,
                    record == null ? "no swap" : $"stage {record.Report.stage}, result {record.Report.result}"))
                return;
            byte[] after = handle.SaveState();
            s_Report.Check("hotswap.state", before.AsSpan().SequenceEqual(after), $"state blob {before.Length} B, after the swap {after.Length} B");
            Render();
            s_Report.Check("hotswap.cache", Driver.LastResources.generation == resources && Driver.LastPreItems == 0 &&
                    Driver.LastPostItems == 0 && (Driver.LastInfo.flags & AgesVsmH.AGES_VSM_INFO_PREV_GPU_DATA) != 0,
                $"resources generation {resources} -> {Driver.LastResources.generation}, {Driver.LastPreItems}+{Driver.LastPostItems} items, flags {Driver.LastInfo.flags}");
            if (hasPipeline)
            {
                Render(3);
                var s = Latest();
                s_Report.Check("hotswap.pages", s.Invalidated == 0, $"{s.Invalidated} pages invalidated after the swap");
            }
            else s_Report.Skip("hotswap.pages", "needs track B");
            skinned.SetActive(true);
        }

        // ---- GPU checks --------------------------------------------------------

        static AgesShadowFrameSample Latest() => World.History.Count > 0 ? World.History.Last() : default;

        // Feedback arrives a few frames late: render until it reports the frame asked for.
        static AgesShadowFrameSample FeedbackOf(Action change)
        {
            Render(4);
            change?.Invoke();
            Render(1);
            uint wanted = (uint)SessionState.GetInt("Ages.Shadows.Frame", 0);
            for (int i = 0; i < 8; i++)
            {
                foreach (var s in World.History)
                    if (s.Frame == wanted) return s;
                Render(1);
            }
            throw new InvalidOperationException($"no GPU feedback for frame {wanted}");
        }

        static void GpuFrames(bool hasPipeline, bool hasClusters, bool hasMeshes)
        {
            string[] pipelineItems = { "cache.hits", "cache.pan", "cache.local", "pool.overflow" };
            if (!hasPipeline)
            {
                foreach (var item in pipelineItems) s_Report.Skip(item, "needs track B");
                s_Report.Skip("reference", "needs track B and track D");
                Capture("main_urp_fallback");
                return;
            }
            var skinned = GameObject.Find(VsmSampleScene.Skinned); // held: Find skips inactive objects
            skinned.SetActive(false);
            var spinner = GameObject.Find(VsmSampleScene.Spinner).transform;

            Render(12);
            var still = FeedbackOf(null);
            s_Report.Check("cache.hits", still.Requested > 0 && still.Allocated == 0 && still.Invalidated == 0,
                $"{still.Requested} requested, {still.Allocated} newly allocated, {still.Invalidated} invalidated on a still frame");

            var pan = FeedbackOf(() => s_Camera.transform.position += new Vector3(10, 0, 0));
            s_Report.Check("cache.pan", pan.Allocated < pan.Requested / 2,
                $"10 m pan: {pan.Allocated} new pages of {pan.Requested} requested");
            s_Camera.transform.position -= new Vector3(10, 0, 0);

            if (hasMeshes || hasClusters)
            {
                var moved = FeedbackOf(() => spinner.Rotate(0, 30, 0));
                s_Report.Check("cache.local", moved.Invalidated > 0 && moved.Invalidated < moved.Requested / 2,
                    $"rotating caster invalidated {moved.Invalidated} of {moved.Requested} pages");
            }
            else s_Report.Skip("cache.local", "needs track D");

            if (hasMeshes && hasClusters) Reference();
            else s_Report.Skip("reference", "needs track D (mesh and cluster casters)");

            AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.Off;
            Render(4);
            Capture("main_vsm");
            AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.ShadowMask;
            Render(2);
            Capture("mask_vsm");
            AgesShadowsRendererFeature.DebugViewOverride = null;

            DebugViews();
            Overflow();
            skinned.SetActive(true);
        }

        // A PNG of every debug view; the ones that always have something to show must change the picture.
        static void DebugViews()
        {
            Color32[] Picture(AgesShadowDebugView view)
            {
                AgesShadowsRendererFeature.DebugViewOverride = view;
                Render(2);
                var tex = AgesTestRender.Read(s_Target);
                AgesTestRender.SavePng(tex, "debug_" + view);
                var pixels = tex.GetPixels32();
                UnityEngine.Object.DestroyImmediate(tex);
                return pixels;
            }
            var plain = Picture(AgesShadowDebugView.Off);
            var changed = new Dictionary<AgesShadowDebugView, int>();
            foreach (AgesShadowDebugView view in Enum.GetValues(typeof(AgesShadowDebugView)))
            {
                if (view == AgesShadowDebugView.Off || view == AgesShadowDebugView.TestPattern) continue;
                var pixels = Picture(view);
                changed[view] = Enumerable.Range(0, pixels.Length).Count(i => !pixels[i].Equals(plain[i]));
            }
            AgesShadowsRendererFeature.DebugViewOverride = null;
            s_Report.Check("debug.views", changed[AgesShadowDebugView.ClipmapLevel] > 0 && changed[AgesShadowDebugView.VirtualPage] > 0 &&
                    changed[AgesShadowDebugView.PhysicalPool] > 0,
                "pixels changed: " + string.Join(", ", changed.Select(c => $"{c.Key} {c.Value}")));
        }

        static void Capture(string name)
        {
            Render(2);
            var tex = AgesTestRender.Read(s_Target);
            AgesTestRender.SavePng(tex, name);
            UnityEngine.Object.DestroyImmediate(tex);
        }

        const string LeafCollider = "reference collider";

        static void Reference()
        {
            var colliders = new List<GameObject>();
            foreach (var vg in UnityEngine.Object.FindObjectsByType<VirtualGeometryRenderer>())
            {
                var go = new GameObject(LeafCollider);
                go.transform.SetPositionAndRotation(vg.transform.position, vg.transform.rotation);
                go.transform.localScale = vg.transform.lossyScale;
                go.AddComponent<MeshCollider>().sharedMesh = VsmSampleScene.LeafMesh(vg.mesh);
                colliders.Add(go);
            }
            Physics.SyncTransforms();
            var light = GameObject.Find(VsmSampleScene.Sun).GetComponent<AgesShadowLight>();
            float angle = light.sunAngle;
            light.sunAngle = 0; // hard shadows, so ray casts can judge them
            AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.ShadowMask;
            try
            {
                var (agree, total, shadowed) = SampleReference("reference_mask", -light.transform.forward);
                if (s_Report.Check("reference", total >= 200 && shadowed >= 10 && agree >= 0.98f * total,
                        $"{agree}/{total} receiver points agree with ray casts ({shadowed} in shadow)"))
                {
                    // The same with HZB caster culling: it must not cull anything that casts.
                    s_Settings.hzbCulling = true;
                    try
                    {
                        World.InvalidateAll();
                        var (a, t, n) = SampleReference("reference_hzb", -light.transform.forward);
                        s_Report.Check("reference.hzb", a >= 0.98f * t && n >= 10, $"{a}/{t} agree with HZB culling on ({n} in shadow)");
                    }
                    finally { s_Settings.hzbCulling = false; }
                    SelfShadow(-light.transform.forward);
                    PrefilteredDistant(-light.transform.forward);
                }
                else
                {
                    Diagnose();
                    Variant("caching off", () => World.CachingDisabled = true, () => World.CachingDisabled = false, -light.transform.forward);
                    Variant("static separation off", () => s_Settings.staticSeparation = false, () => s_Settings.staticSeparation = true,
                        -light.transform.forward);
                }
            }
            finally
            {
                light.sunAngle = angle;
                AgesShadowsRendererFeature.DebugViewOverride = null;
                foreach (var go in colliders) UnityEngine.Object.DestroyImmediate(go);
            }
        }

        // Prefiltered distant shadows end to end: coarser levels ask for pages too, and the shadows stay right.
        static void PrefilteredDistant(Vector3 toLight)
        {
            uint plain = Latest().Requested;
            var errors = new List<string>();
            void Log(string message, string stack, LogType type)
            {
                if (type != LogType.Log && type != LogType.Warning) errors.Add(message);
            }
            Application.logMessageReceived += Log;
            s_Settings.prefilteredDistant = true;
            try
            {
                var (agree, total, shadowed) = SampleReference("reference_prefiltered", toLight);
                Render(2);
                uint filtered = Latest().Requested;
                s_Report.Check("distant.prefiltered", errors.Count == 0 && filtered > plain && shadowed >= 10 && agree >= 0.98f * total,
                    $"{agree}/{total} agree with ray casts ({shadowed} in shadow), {plain} -> {filtered} pages requested" +
                    (errors.Count == 0 ? "" : $", {errors.Count} errors, first: {errors[0]}"));
            }
            finally
            {
                s_Settings.prefilteredDistant = false;
                Application.logMessageReceived -= Log;
            }
        }

        // Virtual geometry writes no camera normals: its leaves, judged by ray casts, with
        // normals taken from depth and with whatever normals lie behind them.
        static void SelfShadow(Vector3 toLight)
        {
            var derived = SampleLeaves("leaves_mask", toLight);
            (int agree, int total, int acne, int missing) without;
            Driver.NormalFallback = false;
            try { without = SampleLeaves("leaves_mask_stale_normals", toLight); }
            finally { Driver.NormalFallback = true; }
            s_Report.Check("vg.selfshadow", derived.total >= 200 && derived.agree >= without.agree - derived.total / 100,
                $"{derived.agree}/{derived.total} leaf pixels agree with ray casts using normals from depth ({derived.acne} dark that should be lit, " +
                $"{derived.missing} lit that should be dark); with the normals left behind them {without.agree}/{without.total} " +
                $"({without.acne} dark, {without.missing} lit)");
        }

        static (int agree, int total, int acne, int missing) SampleLeaves(string png, Vector3 toLight)
        {
            Render(6);
            var mask = AgesTestRender.Read(s_Target);
            AgesTestRender.SavePng(mask, png);
            var random = new System.Random(11);
            int total = 0, acne = 0, missing = 0;
            bool backfaces = Physics.queriesHitBackfaces;
            Physics.queriesHitBackfaces = true;
            for (int i = 0; i < 200000 && total < 512; i++)
            {
                int x = random.Next(Width), y = random.Next(Height);
                var ray = s_Camera.ViewportPointToRay(new Vector3((x + 0.5f) / Width, (y + 0.5f) / Height, 0));
                if (!Physics.Raycast(ray, out var hit, 200) || hit.collider.name != LeafCollider) continue;
                float value = mask.GetPixel(x, y).r;
                if (value > 0.15f && value < 0.85f) continue;
                var normal = Vector3.Dot(hit.normal, ray.direction) > 0 ? -hit.normal : hit.normal;
                bool blocked = Physics.Raycast(hit.point + normal * 0.005f, toLight, 500);
                total++;
                if (blocked && value >= 0.5f) missing++;
                if (!blocked && value < 0.5f) acne++;
            }
            Physics.queriesHitBackfaces = backfaces;
            UnityEngine.Object.DestroyImmediate(mask);
            return (total - acne - missing, total, acne, missing);
        }

        // Compares the shadow mask with ray casts from random ground points the camera sees.
        static (int agree, int total, int shadowed) SampleReference(string png, Vector3 toLight)
        {
            Render(6);
            var mask = AgesTestRender.Read(s_Target);
            AgesTestRender.SavePng(mask, png);
            var random = new System.Random(7);
            int agree = 0, total = 0, shadowed = 0, missing = 0;
            var wrong = new List<string>();
            // Rays leave the ground upwards, so they meet the underside (back faces) of terrain-like casters.
            bool backfaces = Physics.queriesHitBackfaces;
            Physics.queriesHitBackfaces = true;
            for (int i = 0; i < 4000 && total < 256; i++)
            {
                var p = new Vector3((float)random.NextDouble() * 24 - 12, 0, (float)random.NextDouble() * 20 - 6);
                var vp = s_Camera.WorldToViewportPoint(p);
                if (vp.z <= 0 || vp.x < 0.02f || vp.x > 0.98f || vp.y < 0.02f || vp.y > 0.98f) continue;
                // Only points the camera sees directly.
                Vector3 eye = s_Camera.transform.position;
                if (Physics.Linecast(eye, p + (eye - p).normalized * 0.01f)) continue;
                float value = mask.GetPixel((int)(vp.x * Width), (int)(vp.y * Height)).r;
                if (value > 0.15f && value < 0.85f) continue; // penumbra
                bool blocked = Physics.Raycast(p + Vector3.up * 0.02f, toLight, 500);
                total++;
                if (blocked) shadowed++;
                if (blocked == value < 0.5f) { agree++; continue; }
                if (blocked) missing++;
                if (wrong.Count < 8) wrong.Add($"({p.x:0.00},{p.z:0.00}) ray {(blocked ? "shadow" : "lit")} mask {value:0.00}");
            }
            Physics.queriesHitBackfaces = backfaces;
            if (agree < total)
                Debug.Log($"AGES-INFO {png}: {missing} points lit that should be dark, {total - agree - missing} dark that should be lit: {string.Join("; ", wrong)}");
            UnityEngine.Object.DestroyImmediate(mask);
            return (agree, total, shadowed);
        }

        static void Variant(string name, Action on, Action off, Vector3 toLight)
        {
            on();
            try
            {
                World.InvalidateAll();
                var (agree, total, shadowed) = SampleReference("reference_" + name.Replace(' ', '_'), toLight);
                Debug.Log($"AGES-INFO reference with {name}: {agree}/{total} agree ({shadowed} in shadow)");
                Diagnose();
            }
            finally { off(); }
        }

        // When shadows are wrong: did the casters write depth into the pool, and what did they count?
        // Reaches into the pipeline by name, so it can't break the checks if those internals change.
        static void Diagnose()
        {
            try
            {
                World.InvalidateAll();
                Render(1); // everything is drawn again in this frame
                const BindingFlags any = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
                var resources = World.Pipeline.GetType().GetProperty("Resources", any).GetValue(World.Pipeline);
                T Get<T>(string name) => (T)resources.GetType().GetField(name, any).GetValue(resources);

                var pool = Get<RenderTexture>("PhysicalPool");
                var read = AsyncGPUReadback.Request(pool);
                read.WaitForCompletion();
                for (int slice = 0; !read.hasError && slice < read.layerCount; slice++)
                {
                    long written = 0;
                    uint max = 0;
                    foreach (uint v in read.GetData<uint>(slice))
                        if (v != 0) { written++; max = Math.Max(max, v); }
                    Debug.Log($"AGES-INFO pool slice {slice}: {written} texels with depth, max 0x{max:x8}");
                }

                var rects = new uint[Get<GraphicsBuffer>("UncachedPageRects").count * 4];
                Get<GraphicsBuffer>("UncachedPageRects").GetData(rects);
                int uncached = 0;
                for (int i = 0; i < rects.Length; i += 4)
                    if (rects[i] <= rects[i + 2] && rects[i + 1] <= rects[i + 3] && (rects[i + 2] | rects[i + 3]) != 0) uncached++;
                Debug.Log($"AGES-INFO uncached page rects: {uncached} of {rects.Length / 4}; raster views {Driver.LastInfo.raster_view_count}, flags {Driver.LastInfo.flags}");

                foreach (var backend in World.Backends)
                {
                    var stats = backend.GetType().GetField("LastStats", any)?.GetValue(backend) as uint[];
                    var words = stats == null ? "no counters" : string.Join(" ", stats.Select((v, i) => (v, i)).Where(x => x.v != 0).Select(x => $"[{x.i}]={x.v}"));
                    Debug.Log($"AGES-INFO backend {backend.Name}: {(words.Length > 0 ? words : "all counters zero")}");
                }
            }
            catch (Exception e) { Debug.Log($"AGES-INFO diagnosis failed: {e}"); }
        }

        static void Overflow()
        {
            int pages = s_Settings.maxPhysicalPages;
            // The smallest pool is one row (128 pages): ask for sharper shadows so it overflows.
            var sun = GameObject.Find(VsmSampleScene.Sun).GetComponent<AgesShadowLight>();
            float bias = sun.resolutionBias;
            try
            {
                Render(4);
                float before = World.Stats().global_resolution_lod_bias;
                uint start = (uint)SessionState.GetInt("Ages.Shadows.Frame", 0);
                s_Settings.maxPhysicalPages = 64;
                sun.resolutionBias = -3;
                // Dynamic resolution compensates within a few frames, so look at every frame's feedback.
                uint flags = 0;
                float highest = before;
                for (int i = 0; i < 30; i++)
                {
                    Render();
                    foreach (var h in World.History)
                    {
                        if (h.Frame <= start) continue;
                        flags |= h.Overflow;
                        highest = Mathf.Max(highest, h.Bias);
                    }
                }
                s_Report.Check("pool.overflow", (flags & AgesVsmH.AGES_VSM_OVERFLOW_PAGE_POOL) != 0 && highest > before,
                    $"64-page pool: overflow flags 0x{flags:x}, resolution bias {before:0.00} -> {highest:0.00}");
            }
            finally
            {
                s_Settings.maxPhysicalPages = pages;
                sun.resolutionBias = bias;
            }
        }

        // ---- debugger --------------------------------------------------------

        static void DebuggerChecks()
        {
            if (World == null) { s_Report.Check("debugger.cameras", false, "no world"); return; }
            var top = GameObject.Find(VsmSampleScene.TopCamera).GetComponent<Camera>();
            for (int i = 0; i < 4; i++)
            {
                AgesTestRender.Frame(top, s_Target);
                AsyncGPUReadback.WaitAllRequests();
            }
            Render(6);
            int mine = World.History.Count(h => h.Camera == s_Camera), others = World.History.Count(h => h.Camera == top);
            s_Report.Check("debugger.cameras", Driver.Cameras.ContainsKey(s_Camera) && Driver.Cameras.ContainsKey(top) && mine > 0 && others > 0,
                $"{Driver.Cameras.Count} cameras known; {mine} feedback samples from the main camera, {others} from the top camera");

            var window = ScriptableObject.CreateInstance<AgesShadowsDebuggerWindow>();
            try
            {
                var root = new VisualElement();
                window.BuildInto(root); // refreshes with the live world
                var menu = root.Q<ToolbarMenu>();
                s_Report.Check("debugger.picker", menu.text == "Camera: " + VsmSampleScene.MainCamera && menu.menu.MenuItems().Count >= 2,
                    $"'{menu.text}', {menu.menu.MenuItems().Count} cameras to pick");

                var lines = World.DebugDump().Split('\n').Where(l => AgesCasterPicking.TryParse(l, out _, out _, out _)).ToArray();
                var names = lines.Select(l => window.Pick(l, false)).Select(c => c != null ? c.gameObject.name : null).ToArray();
                int matched = names.Count(n => n != null);
                s_Report.Check("debugger.ping", lines.Length >= 4 && matched == lines.Length && names.Distinct().Count() == lines.Length &&
                        names.Contains(VsmSampleScene.StaticCube) && names.Contains(VsmSampleScene.Spinner) &&
                        names.Any(n => n != null && n.StartsWith("Patch")),
                    $"{matched} of {lines.Length} caster lines found their object, {names.Distinct().Count()} distinct: {string.Join(", ", names.Take(6))}");
            }
            finally { UnityEngine.Object.DestroyImmediate(window); }
        }

        // ---- spot and point lights --------------------------------------------

        // A receiver as a user would write one: AgesShadowsLocal in its own shader.
        const string ReceiverShader = @"Shader ""Hidden/AGES/LocalShadowProbe""
{
    SubShader
    {
        Tags { ""RenderPipeline"" = ""UniversalPipeline"" }
        Pass
        {
            Tags { ""LightMode"" = ""UniversalForwardOnly"" }
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include ""Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl""
            #include ""Packages/com.twest.ages.shadows/Shaders/AgesShadowsLocal.hlsl""
            float4 _ProbeLight;
            float4 Vert(float4 p : POSITION) : SV_Position { return TransformObjectToHClip(p.xyz); }
            float4 Frag(float4 position : SV_Position) : SV_Target
            {
                float s = AgesShadowsLocal(GetNormalizedScreenSpaceUV(position.xy), _ProbeLight.xyz);
                return float4(s, s, s, 1);
            }
            ENDHLSL
        }
        Pass
        {
            Tags { ""LightMode"" = ""DepthNormalsOnly"" }
            ZWrite On
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include ""Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl""
            float4 Vert(float4 p : POSITION) : SV_Position { return TransformObjectToHClip(p.xyz); }
            float4 Frag() : SV_Target { return float4(0, 1, 0, 0); }
            ENDHLSL
        }
    }
}
";

        static void LocalLights(bool hasPipeline)
        {
            if (!hasPipeline) { s_Report.Skip("local.shadows", "needs the page pipeline"); return; }
            const string folder = "Assets/AgesVsmTest/Temp";
            var skinned = GameObject.Find(VsmSampleScene.Skinned); // no collider: ray casts can't see it
            skinned.SetActive(false);
            var box = GameObject.CreatePrimitive(PrimitiveType.Cube);
            box.transform.position = new Vector3(2.2f, 0.5f, 4.2f);
            var point = TestLight("AGES test point", LightType.Point, new Vector3(-5.5f, 4.5f, 0), new Vector3(-1.5f, 0, 2.5f), 14);
            var spot = TestLight("AGES test spot", LightType.Spot, new Vector3(5, 6, -1), new Vector3(2.5f, 0, 3), 20);
            var cases = new[] { (name: "point", light: point, aim: new Vector3(-1.5f, 0, 2.5f)), (name: "spot", light: spot, aim: new Vector3(2.5f, 0, 3)) };
            var ground = GameObject.Find(VsmSampleScene.Ground).GetComponent<Renderer>();
            var groundMaterial = ground.sharedMaterial;
            bool backfaces = Physics.queriesHitBackfaces;
            Physics.queriesHitBackfaces = true;
            Material probe = null;
            try
            {
                // After the overflow check the bias eases back over many frames, asking for finer pages as it goes.
                s_Settings.dynamicResolution = false;
                Physics.SyncTransforms();
                AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.LocalShadows;
                uint start = Latest().Frame;
                Render(8);
                var channels = Driver.LocalLights.Select(l => l.light.Light).ToList();
                if (!s_Report.Check("local.frame", channels.Count == 2 && channels.Contains(point) && channels.Contains(spot),
                        $"{channels.Count} local lights in the frame, {Driver.LastInfo.raster_view_count} raster views"))
                    return;

                var mask = AgesTestRender.Read(s_Target);
                AgesTestRender.SavePng(mask, "local_mask");
                foreach (var c in cases)
                {
                    var (agree, total, shadowed, _) = SampleLocal(mask, channels.IndexOf(c.light), c.light, c.aim);
                    s_Report.Check("local." + c.name, total >= 200 && shadowed >= 10 && agree >= 0.98f * total,
                        $"{agree}/{total} receiver points agree with ray casts ({shadowed} in shadow)");
                }
                UnityEngine.Object.DestroyImmediate(mask);

                // Judged once the new casters have turned static and the feedback has caught up.
                Render(24);
                var run = World.History.Where(h => h.Camera == s_Camera && h.Frame > start).ToList();
                Debug.Log("[ages] local light frames, requested/allocated/invalidated pages: " +
                    string.Join(" ", run.Select(h => $"{h.Requested}/{h.Allocated}/{h.Invalidated}")));
                var still = run.Skip(Math.Max(0, run.Count - 12)).ToList();
                s_Report.Check("local.cached", still.Count == 12 && still.All(h => h.Allocated == 0 && h.Invalidated == 0),
                    $"last {still.Count} of {run.Count} still frames with local lights: {still.Sum(h => (long)h.Allocated)} pages " +
                    $"newly allocated, {still.Sum(h => (long)h.Invalidated)} invalidated");

                AgesShadowsRendererFeature.DebugViewOverride = null;
                Directory.CreateDirectory(folder);
                File.WriteAllText(folder + "/LocalShadowProbe.shader", ReceiverShader);
                AssetDatabase.Refresh();
                var shader = AssetDatabase.LoadAssetAtPath<Shader>(folder + "/LocalShadowProbe.shader");
                probe = new Material(shader);
                ground.sharedMaterial = probe;
                foreach (var c in cases)
                {
                    probe.SetVector("_ProbeLight", c.light.transform.position);
                    Render(3);
                    var picture = AgesTestRender.Read(s_Target);
                    AgesTestRender.SavePng(picture, "local_receiver_" + c.name);
                    var (agree, total, shadowed, _) = SampleLocal(picture, 0, c.light, c.aim);
                    s_Report.Check("local.receiver." + c.name, !ShaderUtil.ShaderHasError(shader) && total >= 200 && shadowed >= 10 &&
                            agree >= 0.98f * total,
                        $"AgesShadowsLocal in a custom shader: {agree}/{total} agree with ray casts ({shadowed} in shadow)");
                    UnityEngine.Object.DestroyImmediate(picture);
                }

                // The lights gone: the receiver must not keep reading the old mask.
                point.enabled = spot.enabled = false;
                Render(3);
                var cleared = AgesTestRender.Read(s_Target);
                var after = SampleLocal(cleared, 0, spot, cases[1].aim);
                s_Report.Check("local.cleared", Driver.LocalLights.Count == 0 && after.dark == 0,
                    $"with the lights off the receiver reads lit at {after.total - after.dark}/{after.total} points");
                UnityEngine.Object.DestroyImmediate(cleared);
            }
            finally
            {
                s_Settings.dynamicResolution = true;
                AgesShadowsRendererFeature.DebugViewOverride = null;
                Physics.queriesHitBackfaces = backfaces;
                ground.sharedMaterial = groundMaterial;
                if (probe != null) UnityEngine.Object.DestroyImmediate(probe);
                AssetDatabase.DeleteAsset(folder);
                UnityEngine.Object.DestroyImmediate(point.gameObject);
                UnityEngine.Object.DestroyImmediate(spot.gameObject);
                UnityEngine.Object.DestroyImmediate(box);
                skinned.SetActive(true);
            }
        }

        static Light TestLight(string name, LightType type, Vector3 at, Vector3 aim, float range)
        {
            var go = new GameObject(name, typeof(Light));
            go.transform.position = at;
            go.transform.LookAt(aim);
            var light = go.GetComponent<Light>();
            light.type = type;
            light.range = range;
            light.spotAngle = 80;
            light.intensity = 20;
            light.shadows = LightShadows.Hard;
            go.AddComponent<AgesShadowLight>().sourceRadius = 0; // hard shadows, so ray casts can judge them
            return light;
        }

        // Ground points around aim that the camera sees and the light reaches, against ray casts.
        // dark counts the points the image shows in shadow.
        static (int agree, int total, int shadowed, int dark) SampleLocal(Texture2D image, int channel, Light light, Vector3 aim)
        {
            var random = new System.Random(3);
            int agree = 0, total = 0, shadowed = 0, dark = 0;
            Vector3 eye = s_Camera.transform.position, source = light.transform.position;
            for (int i = 0; i < 20000 && total < 400; i++)
            {
                float radius = Mathf.Sqrt((float)random.NextDouble()) * 3.5f, angle = (float)random.NextDouble() * 2 * Mathf.PI;
                var p = aim + new Vector3(Mathf.Cos(angle) * radius, 0, Mathf.Sin(angle) * radius);
                var vp = s_Camera.WorldToViewportPoint(p);
                if (vp.z <= 0 || vp.x < 0.02f || vp.x > 0.98f || vp.y < 0.02f || vp.y > 0.98f) continue;
                if (Physics.Linecast(eye, p + (eye - p).normalized * 0.01f)) continue;
                if (Vector3.Distance(p, source) > light.range * 0.9f) continue;
                if (light.type == LightType.Spot && Vector3.Angle(p - source, light.transform.forward) > light.spotAngle * 0.5f - 3) continue;
                float value = image.GetPixel((int)(vp.x * Width), (int)(vp.y * Height))[channel];
                if (value > 0.15f && value < 0.85f) continue;
                bool blocked = Physics.Linecast(p + Vector3.up * 0.01f, source);
                total++;
                if (blocked) shadowed++;
                if (value < 0.5f) dark++;
                if (blocked == value < 0.5f) agree++;
            }
            return (agree, total, shadowed, dark);
        }

        // ---- player builds ---------------------------------------------------

        const string ProbeShader = @"Shader ""Hidden/AGES/VariantProbe""
{
    SubShader
    {
        Tags { ""RenderPipeline"" = ""UniversalPipeline"" }
        Pass
        {
            Tags { ""LightMode"" = ""UniversalForward"" }
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma multi_compile _ _MAIN_LIGHT_SHADOWS _MAIN_LIGHT_SHADOWS_CASCADE _MAIN_LIGHT_SHADOWS_SCREEN
            float4 Vert(float4 p : POSITION) : SV_Position { return p; }
            float4 Frag() : SV_Target
            {
            #if defined(_MAIN_LIGHT_SHADOWS_SCREEN)
                return 0.25;
            #elif defined(_MAIN_LIGHT_SHADOWS_CASCADE)
                return 0.5;
            #elif defined(_MAIN_LIGHT_SHADOWS)
                return 0.75;
            #else
                return 1;
            #endif
            }
            ENDHLSL
        }
    }
}
";

        // Builds an asset bundle with a shader that has URP's shadow keywords, through
        // the same prefiltering and stripping a player build runs.
        static void BuildVariants()
        {
            const string folder = "Assets/AgesVsmTest/Temp";
            var old = new AgesPipelineSnapshot();
            try
            {
                Directory.CreateDirectory(folder);
                File.WriteAllText(folder + "/VariantProbe.shader", ProbeShader);
                AssetDatabase.Refresh();
                var renderer = ScriptableObject.CreateInstance<UniversalRendererData>();
                renderer.postProcessData = null;
                AssetDatabase.CreateAsset(renderer, folder + "/ProbeRenderer.asset");
                AgesShadowsSetup.AddFeature(renderer);
                var asset = UniversalRenderPipelineAsset.Create(renderer);
                AssetDatabase.CreateAsset(asset, folder + "/ProbeURP.asset");
                GraphicsSettings.defaultRenderPipeline = asset;
                QualitySettings.renderPipeline = asset;

                AgesShadowsBuildVariants.Disabled = true;
                var without = BuildProbe(folder + "/VariantProbe.shader");
                AgesShadowsBuildVariants.Disabled = false;
                var kept = BuildProbe(folder + "/VariantProbe.shader");
                s_Report.Check("build.variants", kept.screen > 0 && without.screen == 0,
                    $"screen-space shadow variants kept: {kept.screen} of {kept.all} (without our build step {without.screen} of {without.all})");
            }
            finally
            {
                AgesShadowsBuildVariants.Disabled = false;
                old.Restore(); // before the probe asset is deleted, so no setting points at it
                AssetDatabase.DeleteAsset(folder);
            }
        }

        static (int screen, int all) BuildProbe(string shader)
        {
            VariantCounter.Kept = VariantCounter.All = 0;
            const string output = "Library/AgesVsm/variants";
            Directory.CreateDirectory(output);
            BuildPipeline.BuildAssetBundles(output, new[] { new AssetBundleBuild { assetBundleName = "probe", assetNames = new[] { shader } } },
                BuildAssetBundleOptions.ForceRebuildAssetBundle, BuildTarget.StandaloneLinux64);
            return (VariantCounter.Kept, VariantCounter.All);
        }

        /// <summary>Sees what is left after URP's stripping.</summary>
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a build never spans a Play session
        sealed class VariantCounter : IPreprocessShaders
        {
            internal static int Kept { get; set; }
            internal static int All { get; set; }
            public int callbackOrder => 100;

            public void OnProcessShader(Shader shader, ShaderSnippetData snippet, IList<ShaderCompilerData> data)
            {
                if (shader.name != "Hidden/AGES/VariantProbe") return; // any stage: Vulkan compiles them as one
                foreach (var variant in data)
                {
                    All++;
                    if (variant.shaderKeywordSet.GetShaderKeywords().Any(k => k.name == "_MAIN_LIGHT_SHADOWS_SCREEN")) Kept++;
                }
            }
        }

        // ---- editor ----------------------------------------------------------

        static void EditorTools()
        {
            s_Report.Check("editor.audit", AgesEditorAudit.Print(Package), "see the lines above");
            s_Report.Check("editor.windows", AgesWindowCapture.OpenEachWindow(), "see the lines above");

            var go = new GameObject("undo test", typeof(Light));
            var l = go.AddComponent<AgesShadowLight>();
            Undo.IncrementCurrentGroup();
            var so = new SerializedObject(l);
            so.FindProperty("resolutionBias").floatValue = 1.5f;
            so.ApplyModifiedProperties();
            Undo.PerformUndo();
            bool undone = l.resolutionBias == 0;
            Undo.PerformRedo();
            s_Report.Check("editor.undo", undone && Mathf.Approximately(l.resolutionBias, 1.5f), $"undone {undone}, redone {l.resolutionBias}");
            UnityEngine.Object.DestroyImmediate(go);

            var set = AgesShadowsSetup.Validate();
            s_Report.Check("editor.validate", set != null, $"{set.Count} project issues listed");
        }
    }
}
