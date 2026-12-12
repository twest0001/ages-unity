// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Pcg.Editor;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Samples
{
    /// <summary>
    /// Builds Forest.procgraph: the same graph <see cref="ForestGraph"/> builds from
    /// code, as an asset you can open and edit. Run Set Up Forest Sample first.
    /// </summary>
    public static class ForestGraphAsset
    {
        public static string AssetPath => ForestSetup.Folder + "/Forest.procgraph";

        const float Column = 330, Row = 220;

        [MenuItem("Tools/AGES/Procedural Graph/Build Forest Graph")]
        static void Menu()
        {
            var asset = Build();
            if (asset != null) EditorGUIUtility.PingObject(asset);
        }

        static T Generated<T>(string file) where T : Object =>
            AssetDatabase.LoadAssetAtPath<T>($"{ForestSetup.Folder}/Generated/{file}");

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
                Debug.LogError($"[ages] forest graph: {node.GetType().Name} has no {typeof(T).Name} option '{option}'");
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

        static MeshChoice Mesh(string name, int weight, params string[] materials) => new MeshChoice
        {
            mesh = Generated<Mesh>(name + ".asset"),
            weight = weight,
            materials = materials.Select(m => Generated<Material>(m + ".mat")).ToArray(),
        };

        public static ProceduralGraphAsset Build()
        {
            var tree = Generated<Mesh>("Tree.asset");
            var lampPrefab = Generated<GameObject>("LampPost.prefab");
            var logPrefab = Generated<GameObject>("FallenLog.prefab");
            if (tree == null || lampPrefab == null || logPrefab == null)
            {
                Debug.LogError("[ages] run Tools > AGES > Procedural > Set Up Forest Sample first");
                return null;
            }

            // Rebuild in place, so scenes that reference the asset keep working.
            var graph = GraphDatabase.LoadGraph<ProceduralGraph>(AssetPath) ?? GraphDatabase.CreateGraph<ProceduralGraph>(AssetPath);
            graph.UndoBeginRecordGraph("Build forest graph");
            foreach (var node in graph.GetNodes().ToList()) graph.RemoveNode(node);
            foreach (var variable in graph.GetVariables().ToList()) graph.RemoveVariable(variable, true);

            var densityVariable = graph.CreateVariable(ForestGraph.DensityParameter, 0.1f, VariableKind.Local);
            var terrain = Sources(graph, "from_surfaces", ForestGraph.GroundTag, 0, 0);

            var sample = Add<SurfaceSamplerNode>(graph, 1, 0);
            Set(sample, "looseness", 1f);
            Set(sample, PcgNode.ShowOverridesOption, true);
            Wire(graph, terrain, sample, "Surface");
            var density = graph.AddVariableNode(densityVariable, new Vector2(0, Row * 0.7f));
            graph.Connect(density.GetOutputPort(0),
                          sample.GetInputPortByName(PcgNode.OverridePrefix + "points_per_square_meter"));

            var noise = Add<SpatialNoiseNode>(graph, 2, 0);
            Set(noise, "transform_scale", new Vector3(2.5f, 2.5f, 2.5f)); // clumps about 40 m wide
            Set(noise, "contrast", 1.6f);
            Wire(graph, sample, noise);

            var thin = Add<DensityFilterNode>(graph, 3, 0);
            Set(thin, "lower_bound", 0.4f);
            Wire(graph, noise, thin);

            var clearing = Sources(graph, "from_volumes", ForestGraph.ExcludeTag, 3, -1);
            var river = Sources(graph, "from_splines", ForestGraph.RiverTag, 3, 1);
            Node Cut(Node points, int column, int row)
            {
                var difference = Add<DifferenceNode>(graph, column, row);
                Wire(graph, points, difference, "Source");
                Wire(graph, clearing, difference, "Differences");
                Wire(graph, river, difference, "Differences");
                return difference;
            }

            var vary = Add<TransformPointsNode>(graph, 5, 0);
            Set(vary, "rotation_max", new Vector3(0, 360, 0)); // yaw
            Set(vary, "scale_min", new Vector3(0.8f, 0.8f, 0.8f));
            Set(vary, "scale_max", new Vector3(1.2f, 1.2f, 1.2f));
            Wire(graph, Cut(thin, 4, 0), vary);

            var prune = Add<SelfPruningNode>(graph, 6, 0);
            Wire(graph, vary, prune);

            var trees = Add<MeshSpawnerNode>(graph, 7, 0);
            Set(trees, SpawnerWrite.EntriesOption, new MeshChoices
            {
                entries =
                {
                    Mesh("Tree", 6, "Bark", "Leaves"),
                    Mesh("Rock", 2, "Stone"),
                    Mesh("Bush", 3, "Bush"),
                },
            });
            Wire(graph, prune, trees);
            Wire(graph, trees, Add<OutputNode>(graph, 8, 0));

            // Fallen logs.
            var scatter = Add<SurfaceSamplerNode>(graph, 1, 2);
            Set(scatter, "points_per_square_meter", 0.0008f);
            Set(scatter, "point_extents", new Vector3(2, 2, 2));
            Set(scatter, PcgNode.SeedOption, GraphBlobBuilder.DefaultSeed(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER) + 1);
            Wire(graph, terrain, scatter, "Surface");
            var turn = Add<TransformPointsNode>(graph, 2, 2);
            Set(turn, "rotation_max", new Vector3(0, 360, 0));
            Wire(graph, Cut(scatter, 4, 2), turn);
            var logs = Add<PrefabSpawnerNode>(graph, 7, 2);
            Set(logs, SpawnerWrite.EntriesOption, new PrefabChoices { entries = { new PrefabChoice { prefab = logPrefab } } });
            Wire(graph, turn, logs);

            // Lamps every 30 m along the river, lifted and dropped onto the ground.
            var banks = Sources(graph, "from_splines", ForestGraph.RiverTag, 1, 3);
            var posts = Add<SplineSamplerNode>(graph, 2, 3);
            Set(posts, "mode", (PcgSplineMode)AgesPcgNodesH.AGES_PCG_SPLINE_MODE_DISTANCE);
            Set(posts, "distance_increment", 30f);
            Wire(graph, banks, posts, "Spline");
            var lift = Add<TransformPointsNode>(graph, 3, 3);
            Set(lift, "offset_min", new Vector3(0, 200, 0));
            Set(lift, "offset_max", new Vector3(0, 200, 0));
            Set(lift, "absolute_offset", true);
            Wire(graph, posts, lift);
            var drop = Add<WorldRaycastNode>(graph, 4, 3);
            Set(drop, "apply_hit_normal", false); // posts stay upright
            Wire(graph, lift, drop);
            var lamps = Add<PrefabSpawnerNode>(graph, 7, 3);
            Set(lamps, SpawnerWrite.EntriesOption, new PrefabChoices { entries = { new PrefabChoice { prefab = lampPrefab } } });
            Wire(graph, drop, lamps);

            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();
            AssetDatabase.ImportAsset(AssetPath, ImportAssetOptions.ForceUpdate);
            return AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(AssetPath);
        }
    }
}
