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
        public string key;
        public TextureGraphBind bind = TextureGraphBind.Value;
        public int source;               // node id, when bind is Node
        public Vector4 value;
        public string parameter;         // when bind is Parameter
        public Texture2D image;
        public Material material;
        public Gradient gradient;
        public AnimationCurve curve;
    }

    [Serializable]
    public sealed class TextureGraphNode
    {
        public int id = 1;               // nonzero and unique in the graph
        public string op = "ages.tg.constant";
        public int sizeMode, log2Width, log2Height, format;
        public uint seed;
        public List<TextureGraphPinSetting> pins = new List<TextureGraphPinSetting>();
    }

    [Serializable]
    public sealed class TextureGraphParameter
    {
        public string name = "Parameter";
        public int type = 2;             // AGES_TG_TYPE_*
        public Vector4 value;
        public float min, max;
    }

    [Serializable]
    public sealed class TextureGraphOutput
    {
        public string name = "BaseColor";
        public int node = 1;
        public bool sRGB = true, normalMap;
    }

    /// <summary>A texture graph: nodes, exposed parameters and named outputs.</summary>
    [CreateAssetMenu(menuName = "AGES/Texture Graph", fileName = "TextureGraph")]
    public sealed class TextureGraphAsset : ScriptableObject
    {
        [Range(2, 13)] public int log2Width = 10, log2Height = 10;
        public int defaultFormat;
        public List<TextureGraphNode> nodes = new List<TextureGraphNode>();
        public List<TextureGraphParameter> parameters = new List<TextureGraphParameter>();
        public List<TextureGraphOutput> outputs = new List<TextureGraphOutput>();
        /// <summary>The kernels a player build needs. Filled by the editor.</summary>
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
