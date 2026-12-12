// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Ready-made graphs. The kernels here are our own.
using UnityEditor;
using UnityEngine;
using G = Ages.Deform.DeformGraphAsset;

namespace Ages.Deform.Editor
{
    public static class DeformTemplates
    {
        const string SkinKernel = @"KERNEL
{
    const float3x4 M = Bone(Index);
    Position(Index, mul(M, float4(RestPosition(Index), 1)));
    const float4 X = RestTangent(Index);
    const float4 Z = RestNormal(Index);
    Tangent(Index, float4(normalize(mul((float3x3)M, X.xyz)), X.w));
    Normal(Index, float4(normalize(mul((float3x3)M, Z.xyz)), Z.w));
}
";

        [MenuItem("Assets/Create/AGES/Deform/Linear Blend Skinning Graph")]
        static void CreateLinearBlendSkin() =>
            ProjectWindowUtil.CreateAsset(LinearBlendSkin(), "LinearBlendSkin.asset");

        /// <summary>Positions, normals and tangents skinned by the weighted bone matrix.</summary>
        public static G LinearBlendSkin()
        {
            var graph = ScriptableObject.CreateInstance<G>();
            var update = graph.graphs[0];
            update.nodes.Add(Node("mesh", G.NodeKind.Interface, G.DataInterface.Mesh,
                Pin("ReadPosition", true, G.ValueType.Float3),
                Pin("ReadTangentX", true, G.ValueType.Float4),
                Pin("ReadTangentZ", true, G.ValueType.Float4)));
            update.nodes.Add(Node("skin", G.NodeKind.Interface, G.DataInterface.Skin,
                Pin("ReadWeightedBoneMatrix", true, G.ValueType.Float3x4)));
            var kernel = Node("skinning", G.NodeKind.Kernel, G.DataInterface.None,
                Pin("RestPosition", false, G.ValueType.Float3),
                Pin("RestTangent", false, G.ValueType.Float4),
                Pin("RestNormal", false, G.ValueType.Float4),
                Pin("Bone", false, G.ValueType.Float3x4),
                Pin("Position", true, G.ValueType.Float3),
                Pin("Tangent", true, G.ValueType.Float4),
                Pin("Normal", true, G.ValueType.Float4));
            kernel.source = SkinKernel;
            kernel.domain = "Vertex";
            update.nodes.Add(kernel);
            update.nodes.Add(Node("output", G.NodeKind.Interface, G.DataInterface.Output,
                Pin("WritePosition", false, G.ValueType.Float3),
                Pin("WriteTangentX", false, G.ValueType.Float4),
                Pin("WriteTangentZ", false, G.ValueType.Float4)));

            Link(update, "mesh", "ReadPosition", "skinning", "RestPosition");
            Link(update, "mesh", "ReadTangentX", "skinning", "RestTangent");
            Link(update, "mesh", "ReadTangentZ", "skinning", "RestNormal");
            Link(update, "skin", "ReadWeightedBoneMatrix", "skinning", "Bone");
            Link(update, "skinning", "Position", "output", "WritePosition");
            Link(update, "skinning", "Tangent", "output", "WriteTangentX");
            Link(update, "skinning", "Normal", "output", "WriteTangentZ");
            return graph;
        }

        static G.Pin Pin(string name, bool output, G.ValueType type) =>
            new G.Pin { name = name, output = output, type = type, domain = "Vertex" };

        static G.Node Node(string name, G.NodeKind kind, G.DataInterface di, params G.Pin[] pins)
        {
            var node = new G.Node { name = name, kind = kind, dataInterface = di };
            node.pins.AddRange(pins);
            return node;
        }

        static void Link(G.Graph graph, string fromNode, string fromPin, string toNode, string toPin) =>
            graph.links.Add(new G.Link { fromNode = fromNode, fromPin = fromPin, toNode = toNode, toPin = toPin });
    }
}
