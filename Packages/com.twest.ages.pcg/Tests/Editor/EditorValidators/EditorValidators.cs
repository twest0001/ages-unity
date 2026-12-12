// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using Ages.Pcg.Editor;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.UIElements;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Tests
{
    /// <summary>
    /// Batch-mode checks of the graph editor. One run does everything (without -quit):
    ///   -force-vulkan -executeMethod Ages.Pcg.Tests.Validators.RunEditorAll
    /// The parts on their own:
    ///   -executeMethod Ages.Pcg.Tests.Validators.RunAllEditor -quit
    ///   -executeMethod Ages.Pcg.Tests.Validators.GraphWindowReload      (without -quit)
    ///   -force-vulkan -executeMethod Ages.Pcg.Tests.Validators.CaptureEditorShots      (without -quit)
    /// </summary>
    public static partial class Validators
    {
        const string Temp = "Assets/AgesPcgEditorTests";
        const string ForestMenu = "Tools/AGES/Procedural Graph/Build Forest Graph";
        const string ForestAsset = "Assets/AgesPcgSample/Forest.procgraph";

        public static void RunAllEditor() => Batch(NodesGeneratedCheck, GraphRoundtripCheck, ImportCheck, CookEquivalenceCheck,
                                                   InspectionCheck, EditorToolsCheck, InspectorsCheck, EditorKitCheck);

        // ---- everything in one editor run -------------------------------------------------

        const string AllKey = "Ages.Pcg.Tests.All";

        /// <summary>Every check, a domain reload with the graph window open, then the screenshots.</summary>
        public static void RunEditorAll() => OrExit(() =>
        {
            SessionState.SetBool(AllKey, true);
            Watchdog();
            s_Failures = s_ConsoleErrors = 0;
            Application.logMessageReceived += CountErrors;
            try
            {
                foreach (var check in new Action[] { NodesGeneratedCheck, GraphRoundtripCheck, ImportCheck, CookEquivalenceCheck,
                                                     InspectionCheck, EditorToolsCheck, InspectorsCheck, EditorKitCheck })
                    check();
            }
            finally { Application.logMessageReceived -= CountErrors; }
            Debug.Log($"AGES-INFO pcg.editor: {s_Failures} failure(s), {s_ConsoleErrors} console error(s)");
            AssetDatabase.DeleteAsset(Temp);
            GraphWindowReload(); // continues in AfterGraphReload
        });

        // A failure outside a check must not leave the batch editor running.
        static void OrExit(Action action)
        {
            try { action(); }
            catch (Exception e)
            {
                Debug.Log($"AGES-FAIL pcg.editor: {e}");
                if (Application.isBatchMode) EditorApplication.Exit(1);
            }
        }

        [InitializeOnLoadMethod]
        static void Watchdog()
        {
            if (!Application.isBatchMode || !SessionState.GetBool(AllKey, false)) return;
            EditorApplication.update -= TimeOut;
            EditorApplication.update += TimeOut;
        }

        static void TimeOut()
        {
            if (EditorApplication.timeSinceStartup < 1200) return;
            Debug.Log("AGES-FAIL pcg.editor: timed out");
            EditorApplication.Exit(2);
        }

        public static void NodesGenerated() => Batch(NodesGeneratedCheck);
        public static void GraphRoundtrip() => Batch(GraphRoundtripCheck);
        public static void Import() => Batch(ImportCheck);
        public static void CookEquivalence() => Batch(CookEquivalenceCheck);
        public static void Inspect() => Batch(InspectionCheck, EditorToolsCheck, InspectorsCheck);

        static string TempPath(string name)
        {
            if (!AssetDatabase.IsValidFolder(Temp)) AssetDatabase.CreateFolder("Assets", Path.GetFileName(Temp));
            string path = $"{Temp}/{name}";
            AssetDatabase.DeleteAsset(path);
            return path;
        }

        // ---- generated nodes --------------------------------------------------------------

        static void NodesGeneratedCheck() => Report("pcg.nodes_generated", () =>
        {
            var info = new ProcessStartInfo("python3", "-I scripts/gen_pcg_nodes.py --check")
            {
                WorkingDirectory = Path.GetDirectoryName(Application.dataPath),
                RedirectStandardError = true,
                RedirectStandardOutput = true,
                UseShellExecute = false,
            };
            using (var p = Process.Start(info))
            {
                string output = p.StandardOutput.ReadToEnd() + p.StandardError.ReadToEnd();
                p.WaitForExit();
                Check(p.ExitCode == 0, "gen_pcg_nodes.py --check: " + output.Trim());
            }
            var kinds = typeof(AgesPcgNodesH).GetFields(BindingFlags.Public | BindingFlags.Static)
                .Where(f => f.Name.StartsWith("AGES_PCG_NODE_"))
                .ToDictionary(f => f.Name, f => Convert.ToInt32(f.GetValue(null)));
            // Every PcgNode in the graph's assembly is in the Add menu.
            var nodes = TypeCache.GetTypesDerivedFrom<PcgNode>()
                .Where(t => !t.IsAbstract && t.Assembly == typeof(ProceduralGraph).Assembly)
                .Select(t => ((PcgNode)Activator.CreateInstance(t)).Kind).ToList();
            var missing = kinds.Where(k => !nodes.Contains(k.Value)).Select(k => k.Key).ToList();
            Check(missing.Count == 0, "no node class for " + string.Join(", ", missing));
            Check(nodes.Count == nodes.Distinct().Count(), "two node classes share a kind");
            return $"({kinds.Count} kinds, {nodes.Count} node classes, generator up to date)";
        });

        // ---- save and reload --------------------------------------------------------------

        static MethodInfo s_TryGet, s_TrySet;

        static object Read(INodeOption option)
        {
            s_TryGet ??= typeof(INodeOption).GetMethod("TryGetValue");
            var arguments = new object[] { null };
            return (bool)s_TryGet.MakeGenericMethod(option.DataType).Invoke(option, arguments) ? arguments[0] : null;
        }

        static void Write(INodeOption option, object value)
        {
            s_TrySet ??= typeof(INodeOption).GetMethod("TrySetValue");
            s_TrySet.MakeGenericMethod(option.DataType).Invoke(option, new[] { value });
        }

        static string Text(object value)
        {
            switch (value)
            {
                case null: return "null";
                case Object o: return o == null ? "null" : o.name;
                case float f: return f.ToString("R", CultureInfo.InvariantCulture);
                case Vector3 v: return $"{v.x:R},{v.y:R},{v.z:R}";
                case string s: return s;
                case LayerMask mask: return mask.value.ToString();
                case AnimationCurve curve: return string.Join(";", curve.keys.Select(k => $"{k.time:R}:{k.value:R}"));
                case Enum e: return e.ToString();
                case int _:
                case bool _: return value.ToString();
                default: return JsonUtility.ToJson(value);
            }
        }

        // A value unlike the default, still valid for the option.
        static object Other(INodeOption option, object value)
        {
            switch (value)
            {
                case bool b: return !b;
                case int i: return option.Name == "grid_m" ? i * 2 : i + 1; // grid sizes are powers of two
                case float f: return f + 0.25f;
                case Vector3 v: return v + new Vector3(0.5f, 0.25f, 0.125f);
                case LayerMask _: return (LayerMask)5;
                case AnimationCurve _: return new AnimationCurve(new Keyframe(0, 0), new Keyframe(1, 0.5f));
                case Enum e:
                    var values = Enum.GetValues(e.GetType());
                    return values.GetValue((Array.IndexOf(values, e) + 1) % values.Length);
                case string s:
                    if (option.Name == "points") return "1,2,3\n4,5,6";
                    return s.Length == 0 ? "Roundtrip" : s;
                default: return value;
            }
        }

        static string Snapshot(Graph graph)
        {
            var lines = new List<string>();
            foreach (var node in graph.GetNodes().OfType<PcgNode>())
            {
                var options = node.NodeOptions.Select(o => $"{o.Name}={Text(Read(o))}");
                var wires = new List<string>();
                var connected = new List<IPort>();
                foreach (var input in node.GetInputPorts())
                {
                    input.GetConnectedPorts(connected);
                    foreach (var from in connected)
                        wires.Add($"{input.Name}<{(from.GetNode() is PcgNode source ? source.GetType().Name : "value")}.{from.Name}");
                }
                lines.Add($"{node.GetType().Name} [{string.Join("|", options)}] [{string.Join("|", wires)}]");
            }
            lines.Sort(StringComparer.Ordinal);
            return string.Join("\n", lines);
        }

        static void GraphRoundtripCheck() => Report("pcg.graph_roundtrip", () =>
        {
            var logged = new List<string>();
            Application.LogCallback keep = (message, stack, type) =>
            {
                if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) logged.Add(message);
            };
            Application.logMessageReceived += keep;
            try { return RoundTrip(logged); }
            finally { Application.logMessageReceived -= keep; }
        });

        static string RoundTrip(List<string> logged)
        {
            string childPath = TempPath("Child.procgraph");
            var child = GraphTemplates.CreateStarter(childPath);
            Check(child != null, "the starter graph did not import");

            string path = TempPath("RoundTrip.procgraph");
            var graph = GraphDatabase.CreateGraph<ProceduralGraph>(path);
            graph.UndoBeginRecordGraph("Round trip");
            var amount = graph.CreateVariable("Amount", 2.5f, VariableKind.Local);
            var nodes = new List<PcgNode>();
            int column = 0;
            foreach (var (_, type) in GeneratedNodes.All)
            {
                var node = (PcgNode)Activator.CreateInstance(type);
                node.Position = new Vector2(column % 8 * 340, column / 8 * 420);
                column++;
                graph.AddNode(node);
                nodes.Add(node);
            }
            foreach (var node in nodes)
            {
                foreach (var option in node.NodeOptions.ToList())
                {
                    if (option.Name == "graph") Write(option, child);
                    else if (option.Name == "param_name") Write(option, "Amount");
                    else if (option.DataType == typeof(MeshChoices))
                        Write(option, new MeshChoices { entries = { new MeshChoice { mesh = Resources.GetBuiltinResource<Mesh>("Cube.fbx"), weight = 3, category = "a" } } });
                    else if (option.DataType == typeof(PrefabChoices))
                        Write(option, new PrefabChoices { entries = { new PrefabChoice { weight = 4 } } });
                    else
                    {
                        var value = Read(option);
                        if (value != null) Write(option, Other(option, value));
                    }
                }
                node.DefineNode();
            }
            // Wire every data input to the nearest earlier node whose output fits.
            int wired = 0;
            for (int i = 0; i < nodes.Count; i++)
                foreach (var input in nodes[i].GetInputPorts().Where(p => !p.Name.StartsWith(PcgNode.OverridePrefix)).ToList())
                {
                    uint accepts = PortTypes.MaskOf(input.DataType);
                    var output = Enumerable.Range(1, nodes.Count - 1).Select(step => nodes[(i - step + nodes.Count) % nodes.Count])
                        .Where(n => nodes.IndexOf(n) < i)
                        .SelectMany(n => n.GetOutputPorts()).FirstOrDefault(p => (PortTypes.MaskOf(p.DataType) & accepts) != 0);
                    if (output == null) continue;
                    graph.Connect(output, input);
                    wired++;
                }
            var overridden = nodes.First(n => n.GetInputPortByName(PcgNode.OverridePrefix + "points_per_square_meter") != null);
            var variableNode = graph.AddVariableNode(amount, new Vector2(-300, 0));
            graph.Connect(variableNode.GetOutputPort(0),
                          overridden.GetInputPortByName(PcgNode.OverridePrefix + "points_per_square_meter"));
            string before = Snapshot(graph);
            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();

            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            var loaded = GraphDatabase.LoadGraphForImporter<ProceduralGraph>(path);
            Check(loaded != null, "the saved graph does not load");
            string after = Snapshot(loaded);
            Check(loaded.NodeCount == graph.NodeCount, $"{graph.NodeCount} nodes saved, {loaded.NodeCount} loaded");
            var first = before.Split('\n').Except(after.Split('\n')).FirstOrDefault();
            Check(before == after, "changed by saving: " + first);
            Check(AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path) != null, "the graph did not import");
            // The random wiring is not a valid graph: its own findings may be logged.
            var expected = GraphChecks.Structure(loaded).Select(f => f.Message).ToList();
            var unexpected = logged.Where(m => !expected.Any(m.Contains)).ToList();
            Check(unexpected.Count == 0, $"{unexpected.Count} console error(s), first: {unexpected.FirstOrDefault()}");
            return $"({nodes.Count} node kinds, {wired + 1} wires, every option preserved)";
        }

        // ---- the importer -----------------------------------------------------------------

        static ProceduralGraphAsset BuildForest()
        {
            EnsureSample();
            Check(EditorApplication.ExecuteMenuItem(ForestMenu), $"'{ForestMenu}' is missing");
            return LoadForest();
        }

        static ProceduralGraphAsset LoadForest()
        {
            var asset = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(ForestAsset);
            Check(asset != null, "Forest.procgraph did not import to a ProceduralGraphAsset");
            return asset;
        }

        static void ImportCheck() => Report("pcg.import", () =>
        {
            var asset = BuildForest();
            Check(AssetDatabase.GetMainAssetTypeAtPath(ForestAsset) == typeof(ProceduralGraphAsset), "wrong main object type");
            var report = GraphImportReport.For(asset);
            Check(report != null, "no import report");
            var errors = report.diagnostics.Where(d => d.error).Select(d => d.message).ToList();
            Check(errors.Count == 0, "Forest.procgraph: " + string.Join("; ", errors.Take(5)));

            string path = TempPath("Broken.procgraph");
            var graph = GraphDatabase.CreateGraph<ProceduralGraph>(path);
            graph.UndoBeginRecordGraph("Broken");
            var sampler = new SurfaceSamplerNode();
            var filter = new AttributeFilterNode();
            var spawner = new MeshSpawnerNode();
            foreach (var node in new Node[] { sampler, filter, spawner }) graph.AddNode(node);
            var selector = filter.NodeOptions.First(o => o.DataType == typeof(string) && o.Name.EndsWith("_sel"));
            Write(selector, "$Nope[");
            graph.Connect(sampler.GetOutputPortByName("Out"), filter.GetInputPortByName("In"));
            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            var broken = GraphImportReport.Load(path);
            Check(broken != null, "the broken graph has no import report");
            void Expect(PcgNode node, bool error, string word) =>
                Check(broken.diagnostics.Any(d => d.node == node.ID && d.error == error &&
                                                  d.message.IndexOf(word, StringComparison.OrdinalIgnoreCase) >= 0),
                      $"no {(error ? "error" : "warning")} about '{word}' on {node.GetType().Name}; got: " +
                      string.Join(" / ", broken.diagnostics.Select(d => d.message)));
            Expect(sampler, true, "Surface");
            Expect(filter, true, "Nope");
            Expect(spawner, false, "no entries");
            return $"(Forest: {asset.nodes.Length} nodes, {report.diagnostics.Count} warnings; broken graph: {broken.diagnostics.Count} diagnostics on the right nodes)";
        });

        // ---- the editor graph against the code-built graph --------------------------------

        // The data of every batch, without asset ids: those name the host's own meshes.
        static unsafe List<string> Instances(ProceduralWorld world)
        {
            var result = new List<string>();
            foreach (var id in world.BatchIds)
            {
                Check(world.TryGetBatchInfo(id, out var info), $"batch {id:x16} has no info");
                int n = (int)info.instance_count, floats = (int)info.custom_float_count;
                var transforms = new NativeArray<AgesTransform>(n, Allocator.Temp);
                var custom = new NativeArray<float>(n * floats, Allocator.Temp);
                var seeds = new NativeArray<int>(n, Allocator.Temp);
                var customView = floats > 0
                    ? new AgesView { data = custom.GetUnsafePtr(), count = (ulong)n, stride = (uint)(floats * 4) }
                    : default;
                uint read = 0;
                var origin = default(AgesPcgDvec3);
                Check(PcgSystem.Handle.Api.batch_read(PcgSystem.Handle.Context, world.Handle, id, 0, &origin,
                          AgesCore.View(transforms), customView,
                          new AgesView { data = seeds.GetUnsafePtr(), count = (ulong)n, stride = 4 }, &read) >= 0,
                      "batch_read failed");
                ulong hash = 14695981039346656037UL;
                void Mix(void* data, long size)
                {
                    var b = (byte*)data;
                    for (long i = 0; i < size; i++) hash = unchecked((hash ^ b[i]) * 1099511628211UL);
                }
                for (int i = 0; i < n; i++)
                {
                    var t = transforms[i];
                    Mix(&t.rot, sizeof(AgesQuat));
                    Mix(&t.pos, sizeof(AgesVec3));
                    Mix(&t.scale, sizeof(AgesVec3));
                }
                Mix(custom.GetUnsafePtr(), (long)n * floats * 4);
                Mix(seeds.GetUnsafePtr(), (long)n * 4);
                result.Add($"cell {info.cell.x},{info.cell.y} kind {info.kind} entry {info.entry_index} count {n} data {hash:x16}");
                transforms.Dispose();
                custom.Dispose();
                seeds.Dispose();
            }
            result.Sort(StringComparer.Ordinal);
            return result;
        }

        static void CookEquivalenceCheck() => Report("pcg.cook_equivalence", () =>
        {
            BuildForest();
            var s = OpenScene();
            s.Generate();
            Check(s.errors == 0, $"code-built graph: {s.errors} node errors");
            var code = Instances(s.world);
            Check(code.Count > 0, "the code-built graph generated nothing");

            s = OpenScene();
            s.generator.graph = LoadForest(); // opening a scene unloads unreferenced assets
            s.Generate();
            Check(s.errors == 0, $"Forest.procgraph: {s.errors} node errors");
            var editor = Instances(s.world);
            Check(code.Count == editor.Count, $"{code.Count} batches from code, {editor.Count} from Forest.procgraph");
            for (int i = 0; i < code.Count; i++)
                Check(code[i] == editor[i], $"batch {i}: '{code[i]}' from code, '{editor[i]}' from Forest.procgraph");
            int instances = 0;
            foreach (var id in s.world.BatchIds)
                if (s.world.TryGetBatchInfo(id, out var info)) instances += (int)info.instance_count;
            return $"({code.Count} batches, {instances} instances, identical transforms and seeds)";
        });

        // ---- inspection and the tools -----------------------------------------------------

        sealed class Small
        {
            public ProceduralWorld world;
            public ProceduralGenerator generator;
            public ProceduralGraphAsset asset;
            public int attributeNode;
        }

        // A new scene with one generator: a grid of points with an attribute, spawned as cubes.
        static Small SmallScene()
        {
            string path = TempPath("Small.procgraph");
            var graph = GraphDatabase.CreateGraph<ProceduralGraph>(path);
            graph.UndoBeginRecordGraph("Small");
            var grid = new CreatePointsGridNode();
            var attribute = new SpatialNoiseNode(); // writes the noise to "Height"
            var spawner = new MeshSpawnerNode();
            var output = new OutputNode();
            foreach (var node in new Node[] { grid, attribute, spawner, output }) graph.AddNode(node);
            attribute.GetNodeOptionByName("value_target_sel").TrySetValue("Height");
            attribute.GetNodeOptionByName(PcgNode.DebugOption).TrySetValue(true);
            var cube = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
            spawner.GetNodeOptionByName(SpawnerWrite.EntriesOption)
                   .TrySetValue(new MeshChoices { entries = { new MeshChoice { mesh = cube } } });
            graph.Connect(grid.GetOutputPortByName("Out"), attribute.GetInputPortByName("In"));
            graph.Connect(attribute.GetOutputPortByName("Out"), spawner.GetInputPortByName("In"));
            graph.Connect(spawner.GetOutputPortByName("Out"), output.GetInputPortByName("In"));
            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var asset = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
            Check(asset != null, "the test graph did not import");
            var generator = PcgEditorMenus.CreateGenerator(asset, Vector3.zero);
            generator.name = "Inspection Generator";
            generator.size = new Vector3(40, 10, 40);
            var world = ProceduralWorld.Require(generator.gameObject.scene);
            world.ResetWorld();
            return new Small { world = world, generator = generator, asset = asset, attributeNode = Inspection.NodeIndex(asset, attribute.ID) };
        }

        static unsafe void InspectionCheck() => Report("pcg.inspection", () =>
        {
            var s = SmallScene();
            Check(s.world.GenerateNow(60), "generation did not finish");
            Check(Inspection.TryResolve(s.generator, out _, out var handle), "the generator is not registered");
            var owner = new object();
            Check(Inspection.Keep(owner, handle, s.attributeNode), "inspect_set failed");
            try
            {
                s.generator.Regenerate();
                Check(s.world.GenerateNow(60), "regeneration did not finish");
                var cells = Inspection.Cells(s.world, handle);
                AgesPcgCellKey? cell = cells.Count > 0 ? cells[0] : null;
                var items = Inspection.Data(handle, cell, s.attributeNode);
                Check(items.Count > 0 && items[0].elements > 0, "no data for the inspected node");
                long n = items[0].elements;
                var points = Inspection.Points(handle, cell, s.attributeNode, 0, n);
                Check(points.Length == n, $"{points.Length} points for {n} elements");

                AgesPcgCellKey key = cell ?? default;
                AgesPcgCellKey* k = cell.HasValue ? &key : null;
                var raw = new AgesPcgPoint[n];
                ulong written = 0;
                fixed (AgesPcgPoint* p = raw)
                fixed (AgesPcgPoint* mine = points)
                {
                    var view = new AgesView { data = p, count = (ulong)n, stride = (uint)sizeof(AgesPcgPoint) };
                    Check(PcgSystem.Handle.Api.inspect_points(PcgSystem.Handle.Context, handle, k, (uint)s.attributeNode, 0, 0, view,
                                                              &written) >= 0, "inspect_points failed");
                    Check((long)written == n && UnsafeUtility.MemCmp(p, mine, n * sizeof(AgesPcgPoint)) == 0,
                          "the model's points differ from inspect_points");
                }

                var columns = Inspection.Attributes(s.world.Handle, handle, cell, s.attributeNode, 0);
                var height = columns.FirstOrDefault(c => c.name == "Height");
                Check(height.nameId != 0, "no Height attribute; got " + string.Join(", ", columns.Select(c => c.name)));
                var bytes = Inspection.Values(handle, cell, s.attributeNode, 0, height, n, out long rows);
                int size = Inspection.Size(height.type);
                Check(rows > 0 && size > 0, "no values");
                var direct = new byte[n * size];
                fixed (byte* p = direct)
                {
                    var view = new AgesView { data = p, count = (ulong)n, stride = (uint)size };
                    ulong count = 0;
                    Check(PcgSystem.Handle.Api.inspect_values(PcgSystem.Handle.Context, handle, k, (uint)s.attributeNode, 0,
                                                              height.nameId, 0, view, &count) >= 0, "inspect_values failed");
                    Check((long)count == rows, "row counts differ");
                }
                Check(direct.Take((int)(rows * size)).SequenceEqual(bytes.Take((int)(rows * size))), "values differ");

                var window = DataInspectorWindow.Open();
                window.BuildInto(window.rootVisualElement); // batch mode may not call CreateGUI
                window.Watch(s.generator, s.attributeNode);
                window.Refresh();
                s.world.GenerateNow(60);
                window.Refresh();
                Check(window.RowCount == n, $"the Data Inspector lists {window.RowCount} rows, expected {n}");
                string csv = window.Csv;
                Check(csv.StartsWith("#,Position,") && csv.Contains("Height") && csv.Split('\n').Length >= n + 1, "the CSV is incomplete");
                window.Close();
                return $"({n} points, {columns.Count} attribute(s), model and window match the library)";
            }
            finally { Inspection.Release(owner); }
        });

        static void EditorToolsCheck() => Report("pcg.editor_tools", () =>
        {
            var s = SmallScene();
            SceneDrawing.DebugBoxes = true;
            SceneDrawing.Watch();
            Check(s.world.GenerateNow(60), "generation did not finish");
            SceneDrawing.Cells = true;
            SceneDrawing.Points = true;
            SceneDrawing.ShowPoints(s.attributeNode);
            Selection.activeGameObject = s.generator.gameObject;
            SceneDrawing.Rebuild();
            s.world.GenerateNow(60);
            SceneDrawing.Rebuild();
            int boxes = SceneDrawing.DebugBoxCount, points = SceneDrawing.PointCount, cells = SceneDrawing.CellCount;
            SceneDrawing.Cells = false;
            SceneDrawing.Points = false;
            SceneDrawing.Rebuild();
            Check(boxes > 0, "no debug boxes for a node with Debug draw on");
            Check(points > 0, "no points drawn for the chosen node");
            Check(cells > 0, "no cells drawn");

            var profiler = ProceduralProfilerWindow.Open(s.asset);
            profiler.BuildInto(profiler.rootVisualElement); // refreshes
            int rows = profiler.RowCount;
            profiler.Close();
            Check(rows > 0, "the profiler lists no nodes");
            Check(GraphDebug.TryGet(s.asset, s.asset.nodes[0].id, out _), "no live status for a node");

            var path = AssetDatabase.GetAssetPath(s.asset);
            var graph = GraphDatabase.LoadGraph<ProceduralGraph>(path);
            var spawner = graph.GetNodes().OfType<MeshSpawnerNode>().First();
            int before = spawner.Choices.entries.Count;
            var sphere = Resources.GetBuiltinResource<Mesh>("Sphere.fbx");
            Check(SpawnerDrop.Add(spawner, new Object[] { sphere }) == 1 && spawner.Choices.entries.Count == before + 1,
                  "dropping a mesh did not add an entry");
            Check(GraphActions.Cook(graph) != null, "Cook failed");
            return $"({boxes} debug boxes, {points} points, {cells} cell(s), {rows} profiler rows)";
        });

        static void InspectorsCheck() => Report("pcg.editor_inspectors", () =>
        {
            var s = SmallScene();
            var holder = new GameObject("Components");
            var made = new List<Object> { s.generator, s.world, s.asset };
            made.Add(holder.AddComponent<VolumeSource>());
            made.Add(holder.AddComponent<GenerationSource>());
            made.Add(holder.AddComponent<ProceduralSourceTags>());
            foreach (var type in new[] { typeof(SplineSource), typeof(TerrainSource), typeof(MeshSource), typeof(PointSetSource), typeof(ParameterSetSource) })
                made.Add(new GameObject(type.Name).AddComponent(type));
            made.Add(ScriptableObject.CreateInstance<ProceduralPointSet>());
            made.Add(AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(s.asset)));
            foreach (var target in made)
            {
                Check(target != null, "an object to inspect was destroyed");
                var editor = UnityEditor.Editor.CreateEditor(target);
                Check(editor != null, $"{target.GetType().Name}: no inspector was created");
                try
                {
                    var root = editor.CreateInspectorGUI();
                    Check(root != null && root.childCount > 0, $"{target.GetType().Name}: empty inspector");
                }
                finally { Object.DestroyImmediate(editor); }
            }
            return $"({made.Count} inspectors built)";
        });

        // ---- domain reload with the graph window open -------------------------------------

        const string GraphReloadKey = "Ages.Pcg.Tests.GraphReload";

        public static void GraphWindowReload()
        {
            var asset = BuildForest();
            Check(AssetDatabase.OpenAsset(AssetDatabase.LoadMainAssetAtPath(AssetDatabase.GetAssetPath(asset))),
                  "the graph did not open");
            DataInspectorWindow.Open(asset);
            ProceduralProfilerWindow.Open(asset);
            SessionState.SetInt(GraphReloadKey, 1);
            EditorUtility.RequestScriptReload();
        }

        [InitializeOnLoadMethod]
        static void AfterGraphReload()
        {
            if (SessionState.GetInt(GraphReloadKey, 0) == 0) return;
            int errors = 0, frames = 0;
            Application.LogCallback count = (message, stack, type) =>
            {
                if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) errors++;
            };
            Application.logMessageReceived += count;
            EditorApplication.CallbackFunction tick = null;
            tick = () =>
            {
                // A few dozen updates: windows rebuild their UI and refresh on timers.
                foreach (var window in Resources.FindObjectsOfTypeAll<EditorWindow>()) window.Repaint();
                if (++frames < 120) return;
                EditorApplication.update -= tick;
                Application.logMessageReceived -= count;
                SessionState.EraseInt(GraphReloadKey);
                int windows = Resources.FindObjectsOfTypeAll<EditorWindow>().Count(w => w is IGraphWindow);
                Debug.Log(errors == 0 && windows > 0
                    ? $"AGES-PASS pcg.editor_reload ({windows} graph window(s), 0 console errors)"
                    : $"AGES-FAIL pcg.editor_reload: {errors} console error(s), {windows} graph window(s)");
                if (SessionState.GetBool(AllKey, false)) OrExit(CaptureEditorShots); // exits when done
                else if (Application.isBatchMode) EditorApplication.Exit(errors == 0 && windows > 0 ? 0 : 1);
            };
            EditorApplication.update += tick;
        }

        // ---- screenshots ------------------------------------------------------------------

        const string CaptureKey = "Ages.Pcg.Tests.Capture";

        /// <summary>The kit's window screenshots, taken with the forest generating behind them.</summary>
        public static void CaptureEditorShots()
        {
            BuildForest();
            var s = OpenScene();
            s.generator.graph = LoadForest();
            Selection.activeGameObject = s.generator.gameObject;
            SessionState.SetBool(CaptureKey, true);
            FeedCapture(); // entering Play mode may not reload the domain
            AgesWindowCapture.CaptureDocs();
        }

        [InitializeOnLoadMethod]
        static void FeedCapture()
        {
            if (!SessionState.GetBool(CaptureKey, false)) return;
            EditorApplication.update -= Feed;
            EditorApplication.update += Feed;
        }

        static void Feed()
        {
            if (!EditorApplication.isPlaying) return;
            var world = Object.FindAnyObjectByType<ProceduralWorld>();
            if (world == null || !world.IsCreated) return;
            // The capture renders each window after a few frames: generate and refresh at once.
            world.GenerateNow(30);
            foreach (var window in Resources.FindObjectsOfTypeAll<AgesWindow>())
                if (window is DataInspectorWindow || window is ProceduralProfilerWindow) window.Refresh();
        }
    }
}
