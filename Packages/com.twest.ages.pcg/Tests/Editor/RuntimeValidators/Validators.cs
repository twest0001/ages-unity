// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using Ages.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Splines;
using Debug = UnityEngine.Debug;

namespace Ages.Pcg.Tests
{
    /// <summary>
    /// Batch-mode acceptance checks on the Procedural Forest sample. Each logs one
    /// AGES-PASS or AGES-FAIL line.
    ///   -executeMethod Ages.Pcg.Tests.Validators.RunAllRuntime -quit
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static partial class Validators
    {
        const string SampleScene = "Assets/AgesPcgSample/Forest.unity";
        const string SetupMenu = "Tools/AGES/Procedural Graph/Set Up Forest Sample";
        const float CellSize = 64;

        static int s_Failures;
        static int s_ConsoleErrors;

        sealed class Failure : Exception
        {
            public Failure(string why) : base(why) { }
        }

        static void Check(bool ok, string why)
        {
            if (!ok) throw new Failure(why);
        }

        static void Report(string name, Func<string> body)
        {
            try
            {
                string detail = body();
                Debug.Log($"AGES-PASS {name}{(string.IsNullOrEmpty(detail) ? "" : " " + detail)}");
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.Log($"AGES-FAIL {name}: {(e is Failure ? e.Message : e.ToString())}");
            }
        }

        static void Batch(params Action[] checks)
        {
            s_Failures = 0;
            s_ConsoleErrors = 0;
            Application.logMessageReceived += CountErrors;
            try
            {
                foreach (var check in checks) check();
            }
            finally { Application.logMessageReceived -= CountErrors; }
            Debug.Log($"AGES-INFO pcg.runtime: {s_Failures} failure(s), {s_ConsoleErrors} console error(s)");
            if (Application.isBatchMode && (s_Failures > 0 || s_ConsoleErrors > 0)) EditorApplication.Exit(1);
        }

        static void CountErrors(string message, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_ConsoleErrors++;
        }

        public static void RunAllRuntime() => Batch(LayoutCheck, DeterminismCheck, IncrementalSplineCheck, IncrementalTerrainCheck,
                                                    RuntimeGenCheck, QueriesCheck, HotSwapCheck, PerfCheck, RenderCheck, EditorKitCheck);

        public static void Layout() => Batch(LayoutCheck);
        public static void Determinism() => Batch(DeterminismCheck);
        public static void IncrementalSpline() => Batch(IncrementalSplineCheck);
        public static void IncrementalTerrain() => Batch(IncrementalTerrainCheck);
        public static void RuntimeGen() => Batch(RuntimeGenCheck);
        public static void Queries() => Batch(QueriesCheck);
        public static void HotSwap() => Batch(HotSwapCheck);
        public static void Perf() => Batch(PerfCheck);
        public static void Render() => Batch(RenderCheck);

        // ---- domain reload (run without -quit) ----------------------------------------------

        const string ReloadKey = "Ages.Pcg.Tests.Reload";

        public static void DomainReload()
        {
            SessionState.SetInt(ReloadKey, 0);
            Application.logMessageReceived += CountReloadErrors;
            Report("pcg.domain_reload.generate", () =>
            {
                var s = OpenScene();
                s.Generate();
                SessionState.SetInt(ReloadKey + ".batches", s.world.BatchIds.Count);
                return "";
            });
            EditorUtility.RequestScriptReload();
        }

        static void CountReloadErrors(string message, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert)
                SessionState.SetInt(ReloadKey, SessionState.GetInt(ReloadKey, 0) + 1);
        }

        [InitializeOnLoadMethod]
        static void AfterReload()
        {
            if (!Application.isBatchMode || SessionState.GetInt(ReloadKey, -1) < 0) return;
            Application.logMessageReceived += CountReloadErrors;
            EditorApplication.delayCall += () =>
            {
                int expected = SessionState.GetInt(ReloadKey + ".batches", 0);
                Report("pcg.domain_reload", () =>
                {
                    var world = UnityEngine.Object.FindAnyObjectByType<ProceduralWorld>();
                    Check(world != null, "the open scene lost its world");
                    var generator = UnityEngine.Object.FindAnyObjectByType<ProceduralGenerator>();
                    generator.runtimeGeneration = false;
                    Check(world.GenerateNow(240), "generation did not finish after the reload");
                    Check(world.BatchIds.Count == expected, $"{world.BatchIds.Count} batches after the reload, {expected} before");
                    int errors = SessionState.GetInt(ReloadKey, 0);
                    Check(errors == 0, $"{errors} console errors");
                    return $"({expected} batches, 0 console errors)";
                });
                SessionState.EraseInt(ReloadKey);
                if (ContinueEverything()) return;
                EditorApplication.Exit(s_Failures > 0 ? 1 : 0);
            };
        }

        // ---- the scene --------------------------------------------------------------------

        sealed class Scene
        {
            public ProceduralWorld world;
            public ProceduralGenerator generator;
            public Terrain terrain;
            /// <summary>Cells reported generated since the last Clear.</summary>
            public readonly HashSet<(int x, int y)> generated = new HashSet<(int, int)>();
            /// <summary>Cells currently live.</summary>
            public readonly HashSet<(int x, int y)> live = new HashSet<(int, int)>();
            /// <summary>Cells that got a batch event since the last Clear.</summary>
            public readonly HashSet<(int x, int y)> batchCells = new HashSet<(int, int)>();
            public int errors;

            public void Hook()
            {
                world.EventReceived += e =>
                {
                    var cell = (e.cell.x, e.cell.y);
                    switch (e.kind)
                    {
                        case AgesPcgH.AGES_PCG_EVENT_CELL_GENERATED: generated.Add(cell); live.Add(cell); break;
                        case AgesPcgH.AGES_PCG_EVENT_CELL_CLEANED: live.Remove(cell); break;
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_ADDED:
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_CHANGED:
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_REMOVED: batchCells.Add(cell); break;
                        case AgesPcgH.AGES_PCG_EVENT_NODE_ERROR: errors++; break;
                    }
                };
            }

            public void ClearEvents()
            {
                generated.Clear();
                batchCells.Clear();
            }

            public void Generate() => Check(world.GenerateNow(240), "generation did not finish in 240 s");
        }

        static void EnsureSample()
        {
            if (!File.Exists(SampleScene))
                Check(EditorApplication.ExecuteMenuItem(SetupMenu) && File.Exists(SampleScene),
                      $"the sample is missing and '{SetupMenu}' did not create it");
        }

        // A freshly opened sample with a new native world.
        static Scene OpenScene(bool runtimeGeneration = false)
        {
            EnsureSample();
            EditorSceneManager.OpenScene(SampleScene, OpenSceneMode.Single);
            var scene = new Scene
            {
                world = UnityEngine.Object.FindAnyObjectByType<ProceduralWorld>(),
                generator = UnityEngine.Object.FindAnyObjectByType<ProceduralGenerator>(),
                terrain = UnityEngine.Object.FindAnyObjectByType<Terrain>(),
            };
            Check(scene.world != null && scene.generator != null && scene.terrain != null, "the sample scene is incomplete");
            scene.generator.runtimeGeneration = runtimeGeneration;
            scene.world.ResetWorld();
            scene.Hook();
            return scene;
        }

        static SortedDictionary<ulong, string> Fingerprint(ProceduralWorld world)
        {
            var result = new SortedDictionary<ulong, string>();
            foreach (var id in world.BatchIds)
            {
                Check(world.TryGetBatchInfo(id, out var i), $"batch {id:x16} has no info");
                result[id] = $"cell {i.cell.x},{i.cell.y} node {i.node_index} entry {i.entry_index} asset {i.asset_id} " +
                             $"count {i.instance_count} hash {i.content_hash:x16}";
            }
            return result;
        }

        static void Same(SortedDictionary<ulong, string> a, SortedDictionary<ulong, string> b, string what)
        {
            Check(a.Count == b.Count, $"{what}: {a.Count} batches versus {b.Count}");
            foreach (var pair in a)
            {
                Check(b.TryGetValue(pair.Key, out var other), $"{what}: batch {pair.Key:x16} ({pair.Value}) is missing");
                Check(other == pair.Value, $"{what}: batch {pair.Key:x16} is '{pair.Value}' versus '{other}'");
            }
        }

        static HashSet<(int x, int y)> CellsOver(float minX, float minZ, float maxX, float maxZ, float margin)
        {
            var cells = new HashSet<(int, int)>();
            for (int x = Mathf.FloorToInt((minX - margin) / CellSize); x <= Mathf.FloorToInt((maxX + margin) / CellSize); x++)
                for (int y = Mathf.FloorToInt((minZ - margin) / CellSize); y <= Mathf.FloorToInt((maxZ + margin) / CellSize); y++)
                    cells.Add((x, y));
            return cells;
        }

        static void CheckIncremental(Scene s, HashSet<(int x, int y)> allowed, int total)
        {
            Check(s.generated.Count > 0, "no cell regenerated");
            Check(s.generated.Count < total, $"all {total} cells regenerated");
            var outside = s.generated.Where(c => !allowed.Contains(c)).ToList();
            Check(outside.Count == 0, $"{outside.Count} cells outside the change regenerated, e.g. {string.Join(" ", outside.Take(4))}");
            var events = s.batchCells.Where(c => !allowed.Contains(c)).ToList();
            Check(events.Count == 0, $"batch events outside the change, e.g. {string.Join(" ", events.Take(4))}");
        }

        // ---- checks ------------------------------------------------------------------------

        static void LayoutCheck() => Report("pcg.layout", () =>
        {
            var r = BindingLayoutCheck.Check();
            Check(r.Problems.Count == 0, string.Join("; ", r.Problems.Take(8)));
            return $"({r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants)";
        });

        // Batch ids hash the generator's native handle, so id for id comparison is between runs
        // of one generator (REGENERATE bypasses the result cache). A fresh world is then compared
        // on cell, spawner, entry, count and content hash.
        static void DeterminismCheck() => Report("pcg.determinism", () =>
        {
            var s = OpenScene();
            SortedDictionary<ulong, string> reference = null;
            foreach (int workers in new[] { 1, 0, 1, 0 })
            {
                s.world.workerLimit = workers;
                var before = s.world.Stats;
                if (reference != null) s.generator.Regenerate();
                s.Generate();
                Check(s.errors == 0, $"{s.errors} node errors");
                Check(s.world.Stats.tasksRun > before.tasksRun && s.world.Stats.tasksCached == before.tasksCached,
                      "the run was served from the cache");
                var now = Fingerprint(s.world);
                Check(now.Count > 0, "nothing was generated");
                if (reference == null) reference = now;
                else Same(reference, now, $"{(workers == 1 ? "1 worker" : "all workers")} run");
            }
            int cells = s.live.Count;

            s = OpenScene();
            s.Generate();
            var expected = reference.Values.OrderBy(v => v, StringComparer.Ordinal).ToList();
            var fresh = Fingerprint(s.world).Values.OrderBy(v => v, StringComparer.Ordinal).ToList();
            Check(expected.SequenceEqual(fresh), "a fresh world produced different content");
            return $"({cells} cells, {reference.Count} batches, 1 and {Unity.Jobs.LowLevel.Unsafe.JobsUtility.JobWorkerCount + 1} threads, twice each)";
        });

        static void IncrementalSplineCheck() => Report("pcg.incremental_spline", () =>
        {
            var s = OpenScene();
            Check(PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_DIFFERENCE),
                  "the library has no difference node, so the graph does not read the river");
            s.Generate();
            int total = s.live.Count;
            var container = UnityEngine.Object.FindAnyObjectByType<SplineContainer>();
            var before = container.Spline.GetBounds();
            var knot = container.Spline[3];
            var moved = knot;
            moved.Position.x += 12;
            s.ClearEvents();
            container.Spline[3] = moved;
            try
            {
                s.Generate();
                var after = container.Spline.GetBounds();
                var min = Vector3.Min(before.min, after.min);
                var max = Vector3.Max(before.max, after.max);
                CheckIncremental(s, CellsOver(min.x, min.z, max.x, max.z, CellSize), total);
            }
            finally { container.Spline[3] = knot; }
            return $"({s.generated.Count} of {total} cells)";
        });

        static void IncrementalTerrainCheck() => Report("pcg.incremental_terrain", () =>
        {
            var s = OpenScene();
            s.Generate();
            int total = s.live.Count;
            var data = s.terrain.terrainData;
            float perSample = data.size.x / (data.heightmapResolution - 1);
            const float At = 200, Patch = 20;
            int x = Mathf.RoundToInt(At / perSample), n = Mathf.RoundToInt(Patch / perSample);
            var original = data.GetHeights(x, x, n, n);
            var raised = (float[,])original.Clone();
            for (int i = 0; i < n; i++)
                for (int j = 0; j < n; j++) raised[i, j] += 6 / data.size.y;
            var before = Fingerprint(s.world);
            s.ClearEvents();
            data.SetHeights(x, x, raised);
            int changed;
            try
            {
                s.Generate();
                CheckIncremental(s, CellsOver(At, At, At + Patch, At + Patch, CellSize / 2), total);
                var after = Fingerprint(s.world);
                changed = after.Count(p => !before.TryGetValue(p.Key, out var v) || v != p.Value);
                Check(changed > 0, "the output did not change");
            }
            finally { data.SetHeights(x, x, original); }
            return $"({s.generated.Count} of {total} cells, {changed} batches changed)";
        });

        static void RuntimeGenCheck() => Report("pcg.runtime_gen", () =>
        {
            var s = OpenScene(runtimeGeneration: true);
            var source = UnityEngine.Object.FindAnyObjectByType<GenerationSource>();
            Check(source != null, "the sample has no generation source");
            int most = 0;
            var first = new HashSet<(int x, int y)>();
            Vector3 position = default;
            for (float z = 150; z <= 810; z += 60)
            {
                position = new Vector3(500 + 80 * Mathf.Sin(z / 150f), 70, z);
                source.transform.position = position;
                source.transform.rotation = Quaternion.identity;
                s.Generate();
                if (first.Count == 0) first.UnionWith(s.live);
                most = Mathf.Max(most, s.live.Count);
            }
            Check(first.Count > 0, "nothing was generated around the source");
            // Cleanup radius 230 m: about pi * (230 + 45)^2 / 64^2 = 58 cells.
            Check(most <= 80, $"{most} cells were live at once");
            Check(first.Any(c => !s.live.Contains(c)), "cells behind the source were not cleaned");
            var far = s.live.Where(c => Vector2.Distance(new Vector2((c.x + 0.5f) * CellSize, (c.y + 0.5f) * CellSize),
                                                         new Vector2(position.x, position.z)) > 230 + CellSize).ToList();
            Check(far.Count == 0, $"{far.Count} live cells are beyond the cleanup radius");
            return $"(at most {most} live cells, {s.generated.Count} generated along the path)";
        });

        static void QueriesCheck() => Report("pcg.queries", () =>
        {
            var s = OpenScene();
            Check(PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_WORLD_RAYCAST) &&
                  PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_SPLINE_SAMPLER) &&
                  PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_PREFAB_SPAWNER),
                  "the library lacks the spline sampler, world raycast or prefab spawner node");
            s.Generate();
            var lamps = s.world.Prefabs.BatchIds.SelectMany(s.world.Prefabs.Objects)
                         .Where(o => o.name == "LampPost" || o.name == "Lamp Post").ToList();
            Check(lamps.Count >= 20, $"only {lamps.Count} lamps were placed");
            float worst = 0;
            foreach (var lamp in lamps)
            {
                var p = lamp.transform.position;
                worst = Mathf.Max(worst, Mathf.Abs(p.y - s.terrain.SampleHeight(p) - s.terrain.transform.position.y));
            }
            Check(worst < 0.25f, $"a lamp is {worst:F2} m off the terrain");
            return $"({lamps.Count} lamps within {worst:F2} m of the ground)";
        });

        static void HotSwapCheck() => Report("pcg.hotswap", () =>
        {
            var s = OpenScene();
            s.Generate();
            var expected = Fingerprint(s.world);

            // The same generator again (batch ids hash its handle), a few cells per wave.
            s.world.maxNewCellsPerWave = 4;
            s.generator.Regenerate();
            AgesPcgGeneratorInfo info = default;
            int completed = s.world.Stats.cellsCompleted;
            for (int i = 0; i < 2000; i++)
            {
                s.world.Tick(0.01f); // one wave
                if (s.world.TryGetInfo(s.generator, out info) && info.cells_generated > 0 && info.cells_queued > 0 &&
                    s.world.Stats.cellsCompleted > completed) break;
            }
            Check(info.cells_generated > 0 && info.cells_queued > 0 && s.world.Stats.cellsCompleted > completed,
                  $"the swap would not be mid-generation ({info.cells_generated} cells done, {info.cells_queued} queued)");

            // A second copy of the library under another path.
            var handle = PcgSystem.Handle;
            string source = SystemPaths.Resolve(handle);
            string copy = Path.Combine(SystemPaths.ProjectRoot, "Temp", "ages_pcg_swap", Path.GetFileName(source));
            Directory.CreateDirectory(Path.GetDirectoryName(copy));
            File.Copy(source, copy, true);
            uint generation = handle.Generation;
            var record = Ages.HotSwap.Swap(PcgSystem.Name, copy);
            Check(record != null && record.Succeeded, $"the swap failed at stage {record?.Report.stage}");
            Check(handle.Generation != generation, "the library was not replaced");
            s.world.maxNewCellsPerWave = 0;
            s.Generate();
            Same(expected, Fingerprint(s.world), "swapped run");
            return $"({info.cells_generated} cells done and {info.cells_queued} queued at the swap, {expected.Count} batches, " +
                   $"swap {record.Milliseconds:F1} ms, state {record.Report.state_bytes} B)";
        });

        static void PerfCheck() => Report("pcg.perf", () =>
        {
            var s = OpenScene();
            var clock = System.Diagnostics.Stopwatch.StartNew();
            s.Generate();
            double seconds = clock.Elapsed.TotalSeconds;
            var stats = s.world.Stats;
            Check(s.world.TryGetInfo(s.generator, out var info), "no generator info");
            int cells = s.live.Count;
            double waves = stats.milliseconds / 1000;

            // The same again, one frame at a time with the play-mode budget.
            s = OpenScene();
            var frames = new List<double>();
            while (frames.Count < 20000)
            {
                var frame = System.Diagnostics.Stopwatch.StartNew();
                s.world.Tick(s.world.playBudgetMs);
                frames.Add(frame.Elapsed.TotalMilliseconds);
                if (s.world.TryGetInfo(s.generator, out var now) && now.state == AgesPcgH.AGES_PCG_GEN_STATE_IDLE &&
                    now.cells_queued == 0 && frames.Count > 2) break;
            }
            frames.Sort();
            return $"({cells} cells, {stats.points} points in {seconds:F2} s ({stats.points / Math.Max(1e-6, seconds):N0} points/s, " +
                   $"{waves:F2} s in waves), {info.instance_count} instances; frames at {s.world.playBudgetMs} ms budget: " +
                   $"{frames.Count}, median {frames[frames.Count / 2]:F2} ms, 95th {frames[(int)(frames.Count * 0.95)]:F2} ms, " +
                   $"worst {frames[frames.Count - 1]:F2} ms)";
        });

        // The instances reach the screen: a camera shot with them against one without. The two
        // PNGs of each path are left in Logs/.
        static void RenderCheck() => Report("pcg.render", () =>
        {
            Check(SystemInfo.graphicsDeviceType != GraphicsDeviceType.Null, "no graphics device (run without -nographics)");
            bool async = ShaderUtil.allowAsyncCompilation;
            ShaderUtil.allowAsyncCompilation = false;
            try
            {
                var detail = new List<string>();
                foreach (bool fallback in new[] { false, true })
                {
                    string name = fallback ? "instanced" : "brg";
                    var s = OpenScene();
                    s.world.forceInstancedFallback = fallback;
                    s.world.ResetWorld();
                    var camera = UnityEngine.Object.FindAnyObjectByType<Camera>();
                    camera.transform.SetPositionAndRotation(new Vector3(470, 90, 280), Quaternion.Euler(24, 10, 0));
                    var without = Shot(camera, null, name + "-empty"); // before anything is generated
                    s.Generate();
                    var renderer = s.world.Instances;
                    Check(renderer.UsesBatchRendererGroup != fallback, "BatchRendererGroup is not available here");
                    Shot(camera, renderer, null); // compiles the shader variants
                    var with = Shot(camera, renderer, name);
                    int instances = renderer.InstanceCount;
                    int changed = 0;
                    for (int i = 0; i < with.Length; i++)
                        if (Mathf.Abs(with[i].r - without[i].r) + Mathf.Abs(with[i].g - without[i].g) +
                            Mathf.Abs(with[i].b - without[i].b) > 24) changed++;
                    double fraction = changed / (double)with.Length;
                    Check(fraction > 0.05, $"{name}: {instances} instances changed only {fraction:P1} of the picture");
                    detail.Add($"{name} {fraction:P0}");
                }
                return $"(share of pixels covered by instances: {string.Join(", ", detail)})";
            }
            finally { ShaderUtil.allowAsyncCompilation = async; }
        });

        static Color32[] Shot(Camera camera, InstanceRenderer renderer, string name)
        {
            const int Width = 640, Height = 360;
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
            renderer?.DrawFallback();
            var request = new RenderPipeline.StandardRequest { destination = target };
            // Graphics.RenderMeshInstanced draws are picked up by Camera.Render, not by a request.
            if ((renderer == null || renderer.UsesBatchRendererGroup) && RenderPipeline.SupportsRenderRequest(camera, request))
                RenderPipeline.SubmitRenderRequest(camera, request);
            else
            {
                camera.targetTexture = target;
                camera.Render();
                camera.targetTexture = null;
            }
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var texture = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            texture.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            texture.Apply();
            RenderTexture.active = previous;
            var pixels = texture.GetPixels32();
            if (name != null)
                File.WriteAllBytes(Path.Combine(SystemPaths.ProjectRoot, "Logs", $"pcg-render-{name}.png"), texture.EncodeToPNG());
            UnityEngine.Object.DestroyImmediate(texture);
            UnityEngine.Object.DestroyImmediate(target);
            return pixels;
        }

        // docs/EDITOR-UX.md section 16: the shared editor checks for this package.
        static void EditorKitCheck()
        {
            Report("pcg.editor_audit", () => { Check(AgesEditorAudit.Print("com.twest.ages.pcg"), "see the audit lines above"); return ""; });
            Report("pcg.editor_windows", () => { Check(AgesWindowCapture.OpenEachWindow(), "a window failed to open"); return ""; });
        }
    }
}
