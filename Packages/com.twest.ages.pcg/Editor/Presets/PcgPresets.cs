// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Unity.GraphToolkit.Editor;
using Unity.Mathematics;
using UnityEditor;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.Splines;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// Ready-made procedural scenes, one click each: GameObject > AGES > Procedural Graph. Each adds a
    /// configured group to the open scene (ground, source objects, generator), builds its graph asset
    /// under the generated-files folder (Procedural/Presets), generates at once and stays editable.
    /// Only primitives and meshes made here are used, so they work in an empty URP scene.
    /// </summary>
    public static class PcgPresets
    {
        public const string Package = PcgEditorMenus.Package;
        public const string System = "Procedural Graph";

        public static readonly string[] Names = { "Forest Scatter", "Rocks Along a Spline", "Fenced Path", "Village" };

        const float Column = 330, Row = 200;

        [MenuItem("GameObject/AGES/Procedural Graph/Forest Scatter", priority = 30)]
        [AgesPreset(Package, System, "Forest Scatter", Order = 0,
            Description = "Pines and oaks on rolling terrain, thinning out towards the edge of a soft area, with a few boulders.")]
        public static void ForestScatter() => Apply("Forest Scatter", BuildForest);

        [MenuItem("GameObject/AGES/Procedural Graph/Rocks Along a Spline", priority = 31)]
        [AgesPreset(Package, System, "Rocks Along a Spline", Order = 1,
            Description = "Boulders and pebbles scattered along a curve: drag the spline knots and the rocks follow.")]
        public static void RocksAlongSpline() => Apply("Rocks Along a Spline", BuildRocks);

        [MenuItem("GameObject/AGES/Procedural Graph/Fenced Path", priority = 32)]
        [AgesPreset(Package, System, "Fenced Path", Order = 2,
            Description = "Stepping stones with a two-rail fence on both sides, along a spline.")]
        public static void FencedPath() => Apply("Fenced Path", BuildFence);

        [MenuItem("GameObject/AGES/Procedural Graph/Village", priority = 33)]
        [AgesPreset(Package, System, "Village", Order = 3,
            Description = "A small grid of houses with ragged edges, and oak trees around it.")]
        public static void Village() => Apply("Village", BuildVillage);

        /// <summary>One preset's pieces: the scene group and the generator that runs it.</summary>
        sealed class Result
        {
            public GameObject root;
            public ProceduralGenerator generator;
        }

        /// <summary>The generator added by the last preset (for tests and callers).</summary>
        public static ProceduralGenerator Last { get; private set; }

        static void Apply(string name, System.Func<string, Result> build)
        {
            var scene = SceneManager.GetActiveScene();
            if (!scene.IsValid() || !scene.isLoaded) throw new System.InvalidOperationException("Open a scene first.");
            var result = build(name);
            Undo.RegisterCreatedObjectUndo(result.root, "Add " + name);
            Selection.activeGameObject = result.root;
            Last = result.generator;
            Physics.SyncTransforms();
            var generator = result.generator;
            generator.Regenerate();
            var world = generator.World;
            if (world == null || !world.GenerateNow(60))
                Debug.LogWarning($"[ages pcg] {name}: the procedural library is not available, so nothing was generated yet. Open the Hub to check the library.");
            var view = SceneView.lastActiveSceneView;
            if (view != null) view.Frame(new Bounds(result.root.transform.position + Vector3.up * 3, generator.size * 0.6f), true);
        }

        // ---- graph building helpers (as the forest sample's graph asset) ---------------------------------------------

        static T Add<T>(Graph graph, int column, int row) where T : Node, new()
        {
            var node = new T { Position = new Vector2(column * Column, row * Row) };
            graph.AddNode(node);
            return node;
        }

        static void Set<T>(Node node, string option, T value)
        {
            var found = node.GetNodeOptionByName(option);
            if (found == null || !found.TrySetValue(value))
                Debug.LogError($"[ages pcg] preset graph: {node.GetType().Name} has no {typeof(T).Name} option '{option}'");
            node.DefineNode();
        }

        static void Wire(Graph graph, Node from, Node to, string input = "In", string output = "Out") =>
            graph.Connect(from.GetOutputPortByName(output), to.GetInputPortByName(input));

        static GetSourcesNode Sources(Graph graph, string kind, string tag, int column, int row)
        {
            var node = Add<GetSourcesNode>(graph, column, row);
            foreach (var k in new[] { "from_surfaces", "from_splines", "from_volumes", "from_meshes", "from_points", "from_params" })
                Set(node, k, k == kind);
            Set(node, "tags", tag);
            return node;
        }

        static MeshChoice Choice(Mesh mesh, int weight, params Material[] materials) =>
            new MeshChoice { mesh = mesh, weight = weight, materials = materials };

        static MeshSpawnerNode Spawner(Graph graph, int column, int row, params MeshChoice[] choices)
        {
            var node = Add<MeshSpawnerNode>(graph, column, row);
            Set(node, SpawnerWrite.EntriesOption, new MeshChoices { entries = choices.ToList() });
            return node;
        }

        /// <summary>Builds the graph asset the first time; later applications reuse (and keep the edits of) the existing one.</summary>
        static ProceduralGraphAsset GraphAsset(string name, System.Action<Graph> fill)
        {
            string path = AgesPaths.Ensure(AgesPaths.Shared("Procedural") + "/Presets") + $"/{name}.procgraph";
            var existing = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
            if (existing != null) return existing;
            var graph = GraphDatabase.CreateGraph<ProceduralGraph>(path);
            graph.UndoBeginRecordGraph("Create " + name);
            fill(graph);
            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            var asset = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
            if (asset == null) throw new System.InvalidOperationException($"The preset graph {path} did not import.");
            return asset;
        }

        // ---- scene helpers ---------------------------------------------------------------------------------------------

        static Result Group(string name, ProceduralGraphAsset graph, Vector3 size, int seed)
        {
            var root = new GameObject(name);
            SceneManager.MoveGameObjectToScene(root, SceneManager.GetActiveScene());
            var generator = root.AddComponent<ProceduralGenerator>();
            generator.graph = graph;
            generator.size = size;
            generator.seed = seed;
            return new Result { root = root, generator = generator };
        }

        static Terrain Ground(Result r, float width, float hills)
        {
            var terrain = PcgPresetAssets.Ground(r.root.name, width, hills);
            terrain.transform.SetParent(r.root.transform, true);
            terrain.gameObject.AddComponent<TerrainSource>().tags = new[] { "Ground" };
            return terrain;
        }

        static GameObject Curve(Result r, string name, string tag, params Vector3[] points)
        {
            var go = new GameObject(name);
            go.transform.SetParent(r.root.transform, false);
            var container = go.AddComponent<SplineContainer>();
            var spline = new Spline();
            foreach (var p in points) spline.Add(new BezierKnot((float3)p), TangentMode.AutoSmooth);
            container.Spline = spline;
            go.AddComponent<SplineSource>().tags = new[] { tag };
            return go;
        }

        static VolumeSource Area(Result r, string name, string tag, Vector3 size, float steepness)
        {
            var go = new GameObject(name);
            go.transform.SetParent(r.root.transform, false);
            var volume = go.AddComponent<VolumeSource>();
            volume.size = size;
            volume.steepness = steepness;
            volume.tags = new[] { tag };
            return volume;
        }

        // ---- chains shared by the graphs -------------------------------------------------------------------------------

        /// <summary>Lift every point 200 m and drop it onto whatever is below; the rest stays flat unless <paramref name="tilt"/>.</summary>
        static Node Drop(Graph graph, Node from, int column, int row, bool tilt, float lift = 200, float height = 0)
        {
            var up = Add<TransformPointsNode>(graph, column, row);
            Set(up, "offset_min", new Vector3(0, lift, 0));
            Set(up, "offset_max", new Vector3(0, lift, 0));
            Set(up, "absolute_offset", true);
            Wire(graph, from, up);
            var ray = Add<WorldRaycastNode>(graph, column + 1, row);
            Set(ray, "apply_hit_normal", tilt);
            Wire(graph, up, ray);
            if (height == 0) return ray;
            var raise = Add<TransformPointsNode>(graph, column + 2, row);
            Set(raise, "offset_min", new Vector3(0, height, 0));
            Set(raise, "offset_max", new Vector3(0, height, 0));
            Set(raise, "absolute_offset", true);
            Wire(graph, ray, raise);
            return raise;
        }

        static TransformPointsNode Vary(Graph graph, Node from, int column, int row, Vector3 rotationMax, float scaleMin, float scaleMax,
                                        Vector3? rotationMin = null)
        {
            var node = Add<TransformPointsNode>(graph, column, row);
            if (rotationMin.HasValue) Set(node, "rotation_min", rotationMin.Value);
            Set(node, "rotation_max", rotationMax);
            Set(node, "scale_min", Vector3.one * scaleMin);
            Set(node, "scale_max", Vector3.one * scaleMax);
            Wire(graph, from, node);
            return node;
        }

        static SplineSamplerNode Along(Graph graph, GetSourcesNode spline, float spacing, int column, int row)
        {
            var node = Add<SplineSamplerNode>(graph, column, row);
            Set(node, "mode", (PcgSplineMode)AgesPcgNodesH.AGES_PCG_SPLINE_MODE_DISTANCE);
            Set(node, "distance_increment", spacing);
            Wire(graph, spline, node, "Spline");
            return node;
        }

        // ---- 1. forest scatter -----------------------------------------------------------------------------------------

        static Result BuildForest(string name)
        {
            var asset = GraphAsset("PresetForestScatter", graph =>
            {
                var density = graph.CreateVariable("Density", 0.07f, VariableKind.Local);
                var ground = Sources(graph, "from_surfaces", "Ground", 0, 0);
                var area = Sources(graph, "from_volumes", "Falloff", 1, -1);

                var sample = Add<SurfaceSamplerNode>(graph, 1, 0);
                Set(sample, "looseness", 1f);
                Set(sample, PcgNode.ShowOverridesOption, true);
                Wire(graph, ground, sample, "Surface");
                var densityNode = graph.AddVariableNode(density, new Vector2(0, Row * 0.7f));
                graph.Connect(densityNode.GetOutputPort(0), sample.GetInputPortByName(PcgNode.OverridePrefix + "points_per_square_meter"));

                // A soft volume: the density is highest in the middle and falls to nothing a little past the box, with clumps from noise.
                var clumps = Add<SpatialNoiseNode>(graph, 2, 0);
                Set(clumps, "transform_scale", new Vector3(2.2f, 2.2f, 2.2f));
                Set(clumps, "contrast", 1.5f);
                Wire(graph, sample, clumps);
                var fall = Add<IntersectionNode>(graph, 3, 0);
                Wire(graph, clumps, fall);
                Wire(graph, area, fall);
                var thin = Add<DensityFilterNode>(graph, 4, 0);
                Set(thin, "lower_bound", 0.3f);
                Wire(graph, fall, thin);
                var vary = Vary(graph, thin, 5, 0, new Vector3(0, 360, 0), 0.8f, 1.35f);
                var prune = Add<SelfPruningNode>(graph, 6, 0);
                Wire(graph, vary, prune);
                var trees = Spawner(graph, 7, 0,
                    Choice(PcgPresetAssets.Pine, 6, PcgPresetAssets.Bark, PcgPresetAssets.Leaves),
                    Choice(PcgPresetAssets.Oak, 4, PcgPresetAssets.Bark, PcgPresetAssets.Leaves));
                Wire(graph, prune, trees);
                Wire(graph, trees, Add<OutputNode>(graph, 8, 0));

                // A few boulders in the open.
                var scatter = Add<SurfaceSamplerNode>(graph, 1, 2);
                Set(scatter, "points_per_square_meter", 0.004f);
                Set(scatter, "point_extents", new Vector3(1.5f, 1.5f, 1.5f));
                Set(scatter, PcgNode.SeedOption, GraphBlobBuilder.DefaultSeed(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER) + 1);
                Wire(graph, ground, scatter, "Surface");
                var rocks = Vary(graph, scatter, 2, 2, new Vector3(0, 360, 0), 0.6f, 1.8f);
                var boulders = Spawner(graph, 7, 2,
                    Choice(PcgPresetAssets.RockA, 2, PcgPresetAssets.Stone),
                    Choice(PcgPresetAssets.RockB, 1, PcgPresetAssets.Stone));
                Wire(graph, rocks, boulders);
            });
            var r = Group(name, asset, new Vector3(110, 60, 110), 7);
            Ground(r, 100, 2.5f);
            Area(r, "Forest Area", "Falloff", new Vector3(100, 200, 100), 0.5f);
            return r;
        }

        // ---- 2. rocks along a spline -----------------------------------------------------------------------------------

        static Result BuildRocks(string name)
        {
            var asset = GraphAsset("PresetRocksAlongSpline", graph =>
            {
                var path = Sources(graph, "from_splines", "Rocks", 0, 0);
                Node Scatter(float spacing, float spread, float scaleMin, float scaleMax, int row, Mesh[] meshes, int seedOffset)
                {
                    var along = Along(graph, path, spacing, 1, row);
                    Set(along, PcgNode.SeedOption, GraphBlobBuilder.DefaultSeed(AgesPcgNodesH.AGES_PCG_NODE_SPLINE_SAMPLER) + seedOffset);
                    var scatter = Add<TransformPointsNode>(graph, 2, row);
                    Set(scatter, "offset_min", new Vector3(-spread, 0, -spread));
                    Set(scatter, "offset_max", new Vector3(spread, 0, spread));
                    Set(scatter, "absolute_offset", true);
                    Wire(graph, along, scatter);
                    var dropped = Drop(graph, scatter, 3, row, true);
                    var vary = Vary(graph, dropped, 5, row, new Vector3(25, 360, 25), scaleMin, scaleMax, new Vector3(-25, 0, -25));
                    var prune = Add<SelfPruningNode>(graph, 6, row);
                    Wire(graph, vary, prune);
                    var spawn = Spawner(graph, 7, row, meshes.Select((m, i) => Choice(m, 3 - i, PcgPresetAssets.Stone)).ToArray());
                    Wire(graph, prune, spawn);
                    return spawn;
                }
                var boulders = Scatter(4.5f, 3.2f, 1.3f, 2.8f, 0, new[] { PcgPresetAssets.RockA, PcgPresetAssets.RockB, PcgPresetAssets.RockC }, 0);
                var pebbles = Scatter(0.9f, 2.6f, 0.3f, 0.7f, 2, new[] { PcgPresetAssets.RockB, PcgPresetAssets.RockC }, 1);
                var output = Add<OutputNode>(graph, 8, 1);
                Wire(graph, boulders, output);
                Wire(graph, pebbles, output);
            });
            var r = Group(name, asset, new Vector3(110, 60, 110), 21);
            Ground(r, 100, 1.5f);
            Curve(r, "Rock Line", "Rocks", new Vector3(-42, 0, -20), new Vector3(-20, 0, 12), new Vector3(8, 0, -6), new Vector3(30, 0, 20), new Vector3(44, 0, 34));
            return r;
        }

        // ---- 3. fenced path --------------------------------------------------------------------------------------------

        static Result BuildFence(string name)
        {
            var asset = GraphAsset("PresetFencedPath", graph =>
            {
                var path = Sources(graph, "from_splines", "Path", 0, 0);
                var output = Add<OutputNode>(graph, 9, 2);

                // Stepping stones down the middle.
                var stones = Along(graph, path, 0.95f, 1, 0);
                var jitter = Add<TransformPointsNode>(graph, 2, 0);
                Set(jitter, "offset_min", new Vector3(-0.3f, 0, -0.3f));
                Set(jitter, "offset_max", new Vector3(0.3f, 0, 0.3f));
                Wire(graph, stones, jitter);
                var onGround = Drop(graph, jitter, 3, 0, true);
                var turn = Vary(graph, onGround, 5, 0, new Vector3(0, 360, 0), 0.85f, 1.15f);
                var slabs = Spawner(graph, 7, 0, Choice(PcgPresetAssets.Slab, 1, PcgPresetAssets.Gravel));
                Wire(graph, turn, slabs);
                Wire(graph, slabs, output);

                // The fence: posts every 2.5 m and two rails of beads, 1.6 m either side of the path.
                int row = 1;
                foreach (float side in new[] { -1.6f, 1.6f })
                {
                    void Line(float spacing, float height, Mesh mesh, Material material)
                    {
                        var along = Along(graph, path, spacing, 1, row);
                        var apart = Add<TransformPointsNode>(graph, 2, row);
                        Set(apart, "offset_min", new Vector3(side, 0, 0));
                        Set(apart, "offset_max", new Vector3(side, 0, 0));
                        Wire(graph, along, apart);
                        var dropped = Drop(graph, apart, 3, row, false, 200, height);
                        var spawn = Spawner(graph, 7, row, Choice(mesh, 1, material));
                        Wire(graph, dropped, spawn);
                        Wire(graph, spawn, output);
                        row++;
                    }
                    Line(2.5f, 0, PcgPresetAssets.Post, PcgPresetAssets.Wood);
                    Line(0.1f, 0.45f, PcgPresetAssets.RailBead, PcgPresetAssets.Wood);
                    Line(0.1f, 0.9f, PcgPresetAssets.RailBead, PcgPresetAssets.Wood);
                }
            });
            var r = Group(name, asset, new Vector3(110, 60, 110), 33);
            Ground(r, 100, 1.2f);
            Curve(r, "Path", "Path", new Vector3(-40, 0, -25), new Vector3(-15, 0, -5), new Vector3(10, 0, -18), new Vector3(30, 0, 5), new Vector3(42, 0, 28));
            return r;
        }

        // ---- 4. village ------------------------------------------------------------------------------------------------

        static Result BuildVillage(string name)
        {
            var asset = GraphAsset("PresetVillage", graph =>
            {
                var area = Sources(graph, "from_volumes", "Village", 0, -1);
                var grid = Add<CreatePointsGridNode>(graph, 0, 0);
                Set(grid, "grid_extents", new Vector3(70, 70, 0.2f)); // half sizes in right, forward, up order: a flat grid of one layer
                Set(grid, "cell_size", new Vector3(14, 14, 1));
                var ragged = Add<SpatialNoiseNode>(graph, 1, 0);
                Set(ragged, "transform_scale", new Vector3(4f, 4f, 4f));
                Set(ragged, "contrast", 1.4f);
                Wire(graph, grid, ragged);
                var inside = Add<IntersectionNode>(graph, 2, 0);
                Wire(graph, ragged, inside);
                Wire(graph, area, inside);
                var keep = Add<DensityFilterNode>(graph, 3, 0);
                Set(keep, "lower_bound", 0.45f);
                Wire(graph, inside, keep);
                var nudge = Add<TransformPointsNode>(graph, 4, 0);
                Set(nudge, "offset_min", new Vector3(-1.2f, 0, -1.2f));
                Set(nudge, "offset_max", new Vector3(1.2f, 0, 1.2f));
                Set(nudge, "rotation_min", new Vector3(0, -7, 0));
                Set(nudge, "rotation_max", new Vector3(0, 7, 0));
                Set(nudge, "absolute_offset", true);
                Wire(graph, keep, nudge);
                var dropped = Drop(graph, nudge, 5, 0, false);
                var houses = Spawner(graph, 8, 0,
                    Choice(PcgPresetAssets.HouseSmall, 3, PcgPresetAssets.Plaster, PcgPresetAssets.Roof),
                    Choice(PcgPresetAssets.HouseLong, 2, PcgPresetAssets.Plaster, PcgPresetAssets.Roof));
                Wire(graph, dropped, houses);
                var output = Add<OutputNode>(graph, 9, 0);
                Wire(graph, houses, output);

                // Oaks in the countryside, kept out of the village.
                var ground = Sources(graph, "from_surfaces", "Ground", 0, 2);
                var sample = Add<SurfaceSamplerNode>(graph, 1, 2);
                Set(sample, "points_per_square_meter", 0.012f);
                Set(sample, "looseness", 1f);
                Wire(graph, ground, sample, "Surface");
                var cut = Add<DifferenceNode>(graph, 2, 2);
                Wire(graph, sample, cut, "Source");
                Wire(graph, Sources(graph, "from_volumes", "Clearing", 1, 3), cut, "Differences");
                var vary = Vary(graph, cut, 3, 2, new Vector3(0, 360, 0), 0.8f, 1.3f);
                var prune = Add<SelfPruningNode>(graph, 4, 2);
                Wire(graph, vary, prune);
                var oaks = Spawner(graph, 8, 2, Choice(PcgPresetAssets.Oak, 1, PcgPresetAssets.Bark, PcgPresetAssets.Leaves));
                Wire(graph, prune, oaks);
                Wire(graph, oaks, output);
            });
            var r = Group(name, asset, new Vector3(110, 60, 110), 5);
            Ground(r, 100, 0.8f);
            Area(r, "Village Area", "Village", new Vector3(46, 200, 46), 0.3f);
            Area(r, "Village Clearing", "Clearing", new Vector3(64, 200, 64), 1f);
            return r;
        }
    }
}
