// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Texgraph
{
    public enum TextureGraphBind { Default, Node, Value, Parameter }

    [Serializable]
    public sealed class TextureGraphPinSetting
    {
        [Tooltip("Name of the node input this setting is for.")]
        public string key;
        [Tooltip("Where the input value comes from: the default, another node, a fixed value, or a graph parameter.")]
        public TextureGraphBind bind = TextureGraphBind.Value;
        [Tooltip("node id, when bind is Node")]
        public int source;               // node id, when bind is Node
        [Tooltip("Fixed value used when the input is bound to a value.")]
        public Vector4 value;
        [Tooltip("when bind is Parameter")]
        public string parameter;         // when bind is Parameter
        [Tooltip("Image used when the input takes a texture.")]
        public Texture2D image;
        [Tooltip("Material used when the input takes a material.")]
        public Material material;
        [Tooltip("Gradient used when the input takes a gradient.")]
        public Gradient gradient;
        [Tooltip("Curve used when the input takes a curve.")]
        public AnimationCurve curve;
    }

    [Serializable]
    public sealed class TextureGraphNode
    {
        [Tooltip("nonzero and unique in the graph")]
        public int id = 1;               // nonzero and unique in the graph
        [Tooltip("Name of the operation the node performs; the default is a constant.")]
        public string op = "ages.tg.constant";
        [Tooltip("Size mode, width and height as powers of two, and pixel format of the node's result.")]
        public int sizeMode, log2Width, log2Height, format;
        [Tooltip("Random seed of the node; the same seed gives the same result.")]
        public uint seed;
        [Tooltip("Settings for each input of the node.")]
        public List<TextureGraphPinSetting> pins = new List<TextureGraphPinSetting>();
    }

    [Serializable]
    public sealed class TextureGraphParameter
    {
        [Tooltip("Name of the parameter, used to override it from a component or code.")]
        public string name = "Parameter";
        [Tooltip("Numeric code for the parameter type, as compiled by the importer.")]
        public int type = 2;             // AGES_TG_TYPE_*
        [Tooltip("Default value of the parameter; integer, bool, and enum parameters use x.")]
        public Vector4 value;
        [Tooltip("Smallest and largest values the parameter can take.")]
        public float min, max;
    }

    [Serializable]
    public sealed class TextureGraphOutput
    {
        [Tooltip("Name of the output, used to find it from a component or code.")]
        public string name = "BaseColor";
        [Tooltip("Id of the node whose result is this output.")]
        public int node = 1;
        [Tooltip("Treat the output as color data in sRGB, and as a normal map.")]
        public bool sRGB = true, normalMap;
    }

    /// <summary>A texture graph: nodes, exposed parameters and named outputs.</summary>
    [CreateAssetMenu(menuName = "AGES/Texture Graph/Texture Graph", fileName = "TextureGraph")]
    [UnityEngine.Icon("Packages/com.twest.ages.texgraph/Editor/Icons/AgesTexgraphAsset.png")]
    public sealed class TextureGraphAsset : ScriptableObject
    {
        [Range(2, 13)] public int log2Width = 10, log2Height = 10;
        [Tooltip("Pixel format used by nodes that do not set their own.")]
        public int defaultFormat;
        [Tooltip("Nodes that make up the graph.")]
        public List<TextureGraphNode> nodes = new List<TextureGraphNode>();
        [Tooltip("Parameters the graph exposes for overrides.")]
        public List<TextureGraphParameter> parameters = new List<TextureGraphParameter>();
        [Tooltip("Named outputs that components can apply to materials.")]
        public List<TextureGraphOutput> outputs = new List<TextureGraphOutput>();
        /// <summary>The kernels a player build needs. Filled by the editor.</summary>
        [Tooltip("The kernels a player build needs. Filled by the editor.")]
        public ComputeShader[] kernels = Array.Empty<ComputeShader>();

        /// <summary>The graph blob. `images` and `materials` receive what the ids in it stand for.</summary>
        public byte[] Compile(Dictionary<string, TextureGraphOp> ops, Dictionary<ulong, Texture> images = null,
                              Dictionary<ulong, Material> materials = null)
        {
            var b = new TextureGraphBuilder(ops) { DefaultFormat = defaultFormat, Log2Width = log2Width, Log2Height = log2Height };
            var parameterIndex = new Dictionary<string, int>();
            foreach (var p in parameters)
                parameterIndex[p.name] = b.AddParam(p.name, p.type, p.value, p.min, p.max);
            var nodeIndex = new Dictionary<int, int>();
            foreach (var n in nodes)
                nodeIndex.Add(n.id, b.AddNode(n.op, (ulong)n.id, n.sizeMode, n.log2Width, n.log2Height, n.format, n.seed));
            foreach (var n in nodes)
            {
                int index = nodeIndex[n.id];
                var op = ops[n.op];
                foreach (var pin in n.pins)
                {
                    int slot = op.IndexOf(pin.key);
                    if (slot < 0 || pin.bind == TextureGraphBind.Default) continue;
                    if (pin.bind == TextureGraphBind.Node)
                    {
                        if (nodeIndex.TryGetValue(pin.source, out int source)) b.Connect(index, pin.key, source);
                        continue;
                    }
                    if (pin.bind == TextureGraphBind.Parameter)
                    {
                        if (parameterIndex.TryGetValue(pin.parameter ?? "", out int p)) b.BindParam(index, pin.key, p);
                        continue;
                    }
                    int type = op.Pins[slot].Type;
                    if (type == AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF)
                    {
                        if (pin.image == null) continue;
                        ulong id = ImageId(pin.image);
                        b.SetImage(index, pin.key, id);
                        if (images != null) images[id] = pin.image;
                    }
                    else if (type == AgesTexgraphH.AGES_TG_TYPE_HOST_REF)
                    {
                        if (pin.material == null) continue;
                        ulong id = ImageId(pin.material);
                        b.SetHost(index, pin.key, id);
                        if (materials != null) materials[id] = pin.material;
                    }
                    else if (type == AgesTexgraphH.AGES_TG_TYPE_GRADIENT) { if (pin.gradient != null) b.SetGradient(index, pin.key, pin.gradient); }
                    else if (type == AgesTexgraphH.AGES_TG_TYPE_CURVE) { if (pin.curve != null && pin.curve.length > 0) b.SetCurve(index, pin.key, pin.curve); }
                    else b.Set(index, pin.key, pin.value);
                }
            }
            foreach (var o in outputs)
            {
                if (!nodeIndex.TryGetValue(o.node, out int node)) continue;
                uint flags = (o.sRGB ? AgesTexgraphH.AGES_TG_OUTPUT_SRGB : 0u) | (o.normalMap ? AgesTexgraphH.AGES_TG_OUTPUT_NORMAL_MAP : 0u);
                b.AddOutput(o.name, node, flags);
            }
            return b.Build();
        }

        /// <summary>The id of a texture or material for the life of this process.</summary>
        public static ulong ImageId(UnityEngine.Object o) => unchecked((ulong)o.GetHashCode()) + 1UL;
    }
}
