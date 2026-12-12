// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>Creates an example graph: noisy bricks with a colour and a normal map.</summary>
    public static class TextureGraphSample
    {
        [MenuItem("Window/AGES/Texture Graph/Create Sample Graph")]
        public static void Create()
        {
            var asset = ScriptableObject.CreateInstance<TextureGraphAsset>();
            var bricks = Node(asset, 1, "ages.tg.bricks");
            Value(bricks, "bevel", new Vector4(0.1f, 0, 0, 0));
            Node(asset, 2, "ages.tg.noise");
            var height = Node(asset, 3, "ages.tg.blend");
            Link(height, "background", 1);
            Link(height, "foreground", 2);
            Value(height, "mode", new Vector4(3, 0, 0, 0));       // multiply
            Value(height, "opacity", new Vector4(0.35f, 0, 0, 0));
            var colour = Node(asset, 4, "ages.tg.gradient_map");
            Link(colour, "x", 3);
            var ramp = new Gradient();
            ramp.SetKeys(new[]
            {
                new GradientColorKey(new Color(0.55f, 0.52f, 0.48f), 0f),
                new GradientColorKey(new Color(0.45f, 0.16f, 0.09f), 0.2f),
                new GradientColorKey(new Color(0.72f, 0.32f, 0.18f), 1f),
            }, new[] { new GradientAlphaKey(1, 0), new GradientAlphaKey(1, 1) });
            colour.pins.Add(new TextureGraphPinSetting { key = "ramp", gradient = ramp });
            var normal = Node(asset, 5, "ages.tg.normal_from_height");
            Link(normal, "height", 3);
            asset.outputs.Add(new TextureGraphOutput { name = "BaseColor", node = 4 });
            asset.outputs.Add(new TextureGraphOutput { name = "Normal", node = 5, sRGB = false, normalMap = true });

            var path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Texture Graph"), "SampleBricks");
            AssetDatabase.CreateAsset(asset, path);
            TextureGraphEditorKernels.Collect(asset);
            AssetDatabase.SaveAssets();
            Selection.activeObject = asset;
        }

        static TextureGraphNode Node(TextureGraphAsset asset, int id, string op)
        {
            var node = new TextureGraphNode { id = id, op = op };
            asset.nodes.Add(node);
            return node;
        }

        static void Value(TextureGraphNode node, string key, Vector4 value) =>
            node.pins.Add(new TextureGraphPinSetting { key = key, value = value });

        static void Link(TextureGraphNode node, string key, int source) =>
            node.pins.Add(new TextureGraphPinSetting { key = key, bind = TextureGraphBind.Node, source = source });
    }
}
