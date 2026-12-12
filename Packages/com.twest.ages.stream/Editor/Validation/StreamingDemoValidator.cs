// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor.Validation
{
    /// <summary>
    /// -executeMethod Ages.Stream.Editor.Validation.StreamingDemoValidator.Run
    /// Generates the demo, splits it, builds proxies, flies through it three times and
    /// checks the editor tools. Prints AGES-PASS / AGES-FAIL lines; exits 1 on a FAIL.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class StreamingDemoValidator
    {
        const string Package = "com.twest.ages.stream";
        static bool s_Ok;
        static SplitResult s_Split; // keeps the layout loaded across scene opens

        static void Check(bool pass, string id, string detail)
        {
            s_Ok &= pass;
            Debug.Log($"{(pass ? "AGES-PASS" : "AGES-FAIL")} {id} {detail}");
        }

        public static void Run()
        {
            s_Ok = true;
            var trace = Application.GetStackTraceLogType(LogType.Log);
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            try
            {
                Streaming();
                EditorChecks();
                Names();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(false, "validator", $"threw {e.GetType().Name}: {e.Message}");
            }
            finally
            {
                Application.SetStackTraceLogType(LogType.Log, trace);
                Debug.Log(s_Ok ? "AGES-PASS stream.demo all checks" : "AGES-FAIL stream.demo see above");
                if (Application.isBatchMode) EditorApplication.Exit(s_Ok ? 0 : 1);
            }
        }

        static void Streaming()
        {
            var type = TypeCache.GetTypesDerivedFrom<IStreamingDemo>().FirstOrDefault(t => !t.IsAbstract);
            if (type == null)
            {
                Check(false, "split", "no IStreamingDemo: the world streaming sample is not in the project");
                return;
            }
            var demo = (IStreamingDemo)Activator.CreateInstance(type);
            var d = demo.Generate();

            // A clean output folder, so the timings are of a full split.
            AssetDatabase.DeleteAsset(d.folder);
            var split = s_Split = SceneSplitter.Split(d.source, d.settings);
            foreach (var i in split.issues.Where(i => i.Severity == AgesSeverity.Error)) Debug.Log("  split error: " + i.Message);
            if (!split.success)
            {
                Check(false, "split", "the split failed");
                return;
            }
            Debug.Log(split.Report);
            var bake = ProxyBaker.Build(split.layout, d.settings);
            foreach (var i in bake.issues) Debug.Log("  bake: " + i.Message);
            Check(bake.success && bake.built == split.layout.proxies.Count, "bake",
                  $"{bake.built} proxies, {bake.empty} without a mesh, {bake.vertices} vertices, {bake.seconds:0.0} s");

            SplitChecks(d, split);

            var first = FlightRun.Fly(demo, d, split);
            Check(first.coverageMisses == 0 && first.coverageChecked > 0, "coverage",
                  $"{first.coverageMisses} cells late (of {first.coverageChecked} cell-ticks within 0.75 x range), {FlightRun.Ticks} ticks, {first.seconds:0.0} s");
            Check(first.unloadMisses == 0, "unload", $"{first.unloadMisses} cells still loaded 2 s after leaving range");
            float max = first.executorMs.Count > 0 ? first.executorMs.Max() : 0;
            Check(first.maxInFlight <= 4 && max <= 2f, "budget",
                  $"loads in flight max {first.maxInFlight}; executor ms max {max:0.000}, p99 {first.Percentile(0.99f):0.000}, " +
                  $"{first.executorMs.Count} non-blocking ticks, {first.blockingTicks} blocking");
            Check(first.proxyHoles == 0 && first.proxyChecked > 0, "proxies",
                  $"{first.proxyHoles} holes (of {first.proxyChecked} cell-ticks in proxy range after warmup)");
            Check(first.layerEventActivated && first.layerNightFollowed && first.layerBothUnloaded && first.layerNightCapped, "layers",
                  $"event cells {first.eventCells} (activated {first.layerEventActivated}), night cells {first.nightCells} " +
                  $"(capped before {first.layerNightCapped}, followed {first.layerNightFollowed}), both unloaded after {first.layerBothUnloaded}");

            var second = FlightRun.Fly(demo, d, split);
            Check(second.commandHash == first.commandHash, "determinism",
                  $"command log {first.commandHash:x16} / {second.commandHash:x16}, {first.commands} commands, {first.loads} loads");

            // The swap compares two runs without the executor's wall-clock budget: under the
            // budget a slower frame after the swap would move an activation by a tick, which is
            // timing, not state lost in the swap.
            var plain = FlightRun.Fly(demo, d, split, unbudgeted: true);
            var swap = FlightRun.Fly(demo, d, split, swapAtTick: 600, unbudgeted: true);
            Check(swap.swapped && swap.commandHash == plain.commandHash, "swap",
                  $"swap at tick 600 {(swap.swapped ? "done" : "FAILED")}, command log {swap.commandHash:x16} vs {plain.commandHash:x16}, {plain.commands} commands");
        }

        static void SplitChecks(StreamingDemo d, SplitResult split)
        {
            // Names are unique in the demo, so they identify units across scenes.
            var source = EditorSceneManager.OpenScene(AssetDatabase.GetAssetPath(d.source), OpenSceneMode.Single);
            var expected = source.GetRootGameObjects().Select(g => g.name).ToList();
            int links = Links(source).Count;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            var found = new Dictionary<string, int>(StringComparer.Ordinal);
            int linksAfter = 0, badRoots = 0;
            void Count(IEnumerable<Transform> objects)
            {
                foreach (var t in objects) found[t.name] = found.TryGetValue(t.name, out int n) ? n + 1 : 1;
            }
            foreach (var cell in split.layout.cells)
            {
                var scene = EditorSceneManager.OpenScene(cell.scenePath, OpenSceneMode.Additive);
                var roots = scene.GetRootGameObjects();
                if (roots.Length != 1 || roots[0].name != CellLoaderBase.RootName || roots[0].activeSelf) badRoots++;
                else
                {
                    Count(roots[0].transform.Cast<Transform>().Where(t => !t.TryGetComponent<StreamProxy>(out _)));
                    linksAfter += Links(scene).Count;
                }
                EditorSceneManager.CloseScene(scene, true);
            }
            var persistent = EditorSceneManager.OpenScene(split.persistentScenePath, OpenSceneMode.Single);
            Count(persistent.GetRootGameObjects().Select(g => g.transform));
            linksAfter += Links(persistent).Count;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            int missing = expected.Count(n => !found.ContainsKey(n));
            int twice = expected.Count(n => found.TryGetValue(n, out int k) && k > 1);

            var again = SceneSplitter.Split(d.source, d.settings);
            Check(split.cells > 100 && badRoots == 0 && missing == 0 && twice == 0 && links > 0 && linksAfter == links &&
                  again.success && again.layout.layoutHash == split.layout.layoutHash && again.scenesWritten == 0,
                  "split",
                  $"{split.cells} cells, {expected.Count} units ({missing} missing, {twice} twice), {badRoots} bad roots, " +
                  $"{linksAfter}/{links} references kept, hash {split.layout.layoutHash:x16} again {again.layout.layoutHash:x16} " +
                  $"({again.scenesWritten} scenes rewritten), {split.seconds:0.0} s then {again.seconds:0.0} s");
        }

        /// <summary>Object references between GameObjects that survived: field "neighbour" of the demo's links.</summary>
        static List<Object> Links(Scene scene)
        {
            var result = new List<Object>();
            foreach (var root in scene.GetRootGameObjects())
                foreach (var behaviour in root.GetComponentsInChildren<MonoBehaviour>(true))
                {
                    if (behaviour == null) continue;
                    using var so = new SerializedObject(behaviour);
                    var p = so.FindProperty("neighbour");
                    if (p != null && p.objectReferenceValue != null) result.Add(p.objectReferenceValue);
                }
            return result;
        }

        static void EditorChecks()
        {
            s_Ok &= AgesEditorAudit.Print(Package);
            s_Ok &= AgesWindowCapture.OpenEachWindow();

            var go = new GameObject("undo probe");
            var settings = ScriptableObject.CreateInstance<StreamingSettings>();
            var layer = ScriptableObject.CreateInstance<StreamLayer>();
            var edits = new (Object target, string property)[]
            {
                (settings, "defaultGrid"), (layer, "priority"),
                (go.AddComponent<StreamingWorld>(), "executionBudgetMs"), (go.AddComponent<StreamingSource>(), "extraRadius"),
                (go.AddComponent<StreamGridOverride>(), "grid"), (go.AddComponent<StreamLayerMember>(), "layers.Array.size"),
                (go.AddComponent<StreamProxy>(), "proxyIndex"),
            };
            var failed = new List<string>();
            foreach (var (target, property) in edits)
            {
                float Read()
                {
                    var p = new SerializedObject(target).FindProperty(property);
                    return p.propertyType == SerializedPropertyType.Float ? p.floatValue : p.intValue;
                }
                float before = Read();
                Undo.IncrementCurrentGroup();
                var so = new SerializedObject(target);
                var prop = so.FindProperty(property);
                if (prop.propertyType == SerializedPropertyType.Float) prop.floatValue += 1;
                else prop.intValue += 1;
                so.ApplyModifiedProperties();
                Undo.IncrementCurrentGroup();
                Undo.PerformUndo();
                bool undone = Mathf.Approximately(Read(), before);
                Undo.PerformRedo();
                if (!undone || !Mathf.Approximately(Read(), before + 1)) failed.Add(target.GetType().Name);
            }
            Check(failed.Count == 0, "editor.undo", failed.Count == 0 ? $"{edits.Length} inspector edits undo and redo"
                                                                     : "failed for " + string.Join(", ", failed));
            Object.DestroyImmediate(go);
            Object.DestroyImmediate(settings);
            Object.DestroyImmediate(layer);
        }

        static void Names()
        {
            // Product terms that must not appear; built up so this file does not match itself.
            var banned = new Regex(string.Join("|", "World ?Partition", "Data ?Layers?\\b", "H" + "LOD", "Nan" + "ite",
                                               "Lum" + "en\\b", "State" + "Tree", "Niag" + "ara"), RegexOptions.IgnoreCase);
            var folders = new[] { "Packages/" + Package + "/Editor", "Packages/" + Package + "/Tests/Editor",
                                  "Packages/" + Package + "/Documentation~", "Assets/AgesSamples/WorldStreaming" };
            var hits = new List<string>();
            int files = 0;
            foreach (string folder in folders.Where(Directory.Exists))
                foreach (string file in Directory.GetFiles(folder, "*", SearchOption.AllDirectories))
                {
                    if (!Regex.IsMatch(file, @"\.(cs|uss|uxml|json|md|asmdef)$") || file.Replace('\\', '/').Contains("/Generated/")) continue;
                    files++;
                    if (banned.IsMatch(File.ReadAllText(file))) hits.Add(file);
                }
            Check(hits.Count == 0, "names", hits.Count == 0 ? $"no product terms in {files} files" : string.Join(", ", hits));
        }
    }
}
