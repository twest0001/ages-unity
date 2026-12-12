// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>Authors a small node graph through the Graph Toolkit API: noisy bricks with a colour and a normal map.</summary>
    public static class TextureGraphDocumentSample
    {
        [MenuItem("Tools/AGES/Texture Graph/Create Sample Node Graph")]
        public static void Create()
        {
            var folder = Ages.EditorKit.AgesPaths.Ensure(Ages.EditorKit.AgesPaths.Shared("Texture Graph"));
            string path = Ages.EditorKit.AgesPaths.Unique(folder, "SampleBricks", TextureGraphDocument.AssetExtension);
            Author(path);
            AssetDatabase.ImportAsset(path);
            Selection.activeObject = AssetDatabase.LoadMainAssetAtPath(path);
        }

        /// <summary>Writes the sample at `path` (a .agtg). The parameter "Bevel" drives the brick bevel.</summary>
        public static void Author(string path)
        {
            var graph = GraphDatabase.CreateGraph<TextureGraphDocument>(path);
            graph.UndoBeginRecordGraph("Author sample graph");

            var bevel = graph.CreateVariable("Bevel", 0.1f, VariableKind.Input);
            var bricks = Op("ages.tg.bricks");
            var noise = Op("ages.tg.noise");
            var blend = Op("ages.tg.blend");
            var colour = Op("ages.tg.gradient_map");
            var normal = Op("ages.tg.normal_from_height");
            var settings = new GraphSettingsNode();
            var baseColor = new TextureOutputNode();
            var normalOut = new TextureOutputNode();
            foreach (var node in new Node[] { settings, bricks, noise, blend, colour, normal, baseColor, normalOut })
                graph.AddNode(node);

            graph.Connect(graph.AddVariableNode(bevel, new Vector2(-600, 0)).GetOutputPorts().First(), In(bricks, "bevel"));
            graph.Connect(Out(bricks), In(blend, "background"));
            graph.Connect(Out(noise), In(blend, "foreground"));
            In(blend, "mode").TrySetValue(BlendMode(3)); // multiply
            In(blend, "opacity").TrySetValue(0.35f);
            graph.Connect(Out(blend), In(colour, "x"));
            colour.GetNodeOptionByName(OpNode.TextPrefix + "ramp").TrySetValue("0:#8C857A 0.2:#732917 1:#B8522E");
            graph.Connect(Out(blend), In(normal, "height"));
            graph.Connect(Out(colour), baseColor.GetInputPortByName(TextureOutputNode.InputPort));
            graph.Connect(Out(normal), normalOut.GetInputPortByName(TextureOutputNode.InputPort));
            baseColor.GetNodeOptionByName(TextureOutputNode.NameOption).TrySetValue("BaseColor");
            normalOut.GetNodeOptionByName(TextureOutputNode.NameOption).TrySetValue("Normal");
            normalOut.GetNodeOptionByName(TextureOutputNode.SrgbOption).TrySetValue(false);
            normalOut.GetNodeOptionByName(TextureOutputNode.NormalOption).TrySetValue(true);
            settings.GetNodeOptionByName(GraphSettingsNode.WidthOption).TrySetValue(8);
            settings.GetNodeOptionByName(GraphSettingsNode.HeightOption).TrySetValue(8);

            graph.UndoEndRecordGraph();
            GraphDatabase.SaveGraph(graph);
        }

        static object BlendMode(int value)
        {
            var type = typeof(OpNode).Assembly.GetTypes().First(t => t.IsEnum && t.Name.StartsWith("Blend", StringComparison.Ordinal));
            return Enum.ToObject(type, value);
        }

        /// <summary>A node of the op named `name`, found among the generated node classes.</summary>
        public static Node Op(string name)
        {
            var type = typeof(OpNode).Assembly.GetTypes()
                .Where(t => t.IsSubclassOf(typeof(OpNode)) && !t.IsAbstract)
                .FirstOrDefault(t => ((OpNode)Activator.CreateInstance(t)).OpName == name);
            if (type == null) throw new InvalidOperationException("no node class for " + name + "; regenerate the node classes");
            return (Node)Activator.CreateInstance(type);
        }

        static IPort In(INode node, string pin) => node.GetInputPortByName(OpNode.PinPrefix + pin);
        static IPort Out(INode node) => node.GetOutputPortByName(OpNode.OutputPort);
    }
}
