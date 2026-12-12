// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>The graph a "Create graph" button starts from: cubes scattered on the terrain.</summary>
    internal static class GraphTemplates
    {
        public static ProceduralGraphAsset CreateStarter(string path)
        {
            var graph = GraphDatabase.CreateGraph<ProceduralGraph>(path);
            graph.UndoBeginRecordGraph("Create starter graph");
            var sources = new GetSourcesNode { Position = new Vector2(0, 0) };
            var sampler = new SurfaceSamplerNode { Position = new Vector2(320, 0) };
            var spawner = new MeshSpawnerNode { Position = new Vector2(640, 0) };
            var output = new OutputNode { Position = new Vector2(960, 0) };
            foreach (var node in new Node[] { sources, sampler, spawner, output }) graph.AddNode(node);
            foreach (var kind in new[] { "from_splines", "from_volumes", "from_meshes", "from_points" })
                sources.GetNodeOptionByName(kind).TrySetValue(false);
            graph.Connect(sources.GetOutputPortByName("Out"), sampler.GetInputPortByName("Surface"));
            graph.Connect(sampler.GetOutputPortByName("Out"), spawner.GetInputPortByName("In"));
            graph.Connect(spawner.GetOutputPortByName("Out"), output.GetInputPortByName("In"));
            var cube = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
            spawner.GetNodeOptionByName(SpawnerWrite.EntriesOption)
                   .TrySetValue(new MeshChoices { entries = { new MeshChoice { mesh = cube } } });
            GraphDatabase.SaveGraph(graph);
            graph.UndoEndRecordGraph();
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            return AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
        }

        /// <summary>Creates the starter next to the other assets, without asking for a name.</summary>
        public static ProceduralGraphAsset CreateStarterInAssets(string name) =>
            CreateStarter(Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Procedural"), name, "procgraph"));
    }
}
