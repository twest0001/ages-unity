// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Deform
{
    /// <summary>
    /// The authoring form of a deformer graph. Plain data, edited in the Inspector
    /// (or by a graph editor) and cooked by the editor assembly. Nodes and pins are
    /// referred to by name; names are unique within a graph and a node.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Deform/Graph", fileName = "DeformGraph")]
    public sealed class DeformGraphAsset : ScriptableObject
    {
        public enum GraphType { Setup, Update, Triggered }
        // Values are those of AGES_DEFORM_NODE_*.
        public enum NodeKind { Kernel = 1, Interface, Constant, Variable, Resource, LoopEntry, LoopReturn }
        // Values are those of AGES_DEFORM_DI_*.
        public enum DataInterface
        {
            None, Mesh, Skin, Morph, Mask, DuplicatedVertices, Connectivity, HalfEdge, Buffer, Output, Scene, Component
        }
        // Values are those of AGES_DEFORM_TYPE_*.
        public enum ValueType
        {
            None, Bool, Float, Float2, Float3, Float4, Int, Int2, Int3, Int4, UInt, UInt2, UInt3, UInt4, Float3x4, Float4x4
        }
        public enum WriteMode { Set = 0, Add = 1, Min = 2, Max = 4 }

        [Serializable]
        public class Pin
        {
            /// <summary>Interface pins: the function name, e.g. "ReadPosition".</summary>
            public string name;
            public bool output;
            public ValueType type = ValueType.Float3;
            /// <summary>Data domain, e.g. "Vertex"; empty for a single value.</summary>
            public string domain = "";
            public WriteMode writeMode;
        }

        [Serializable]
        public class Node
        {
            public string name;
            public NodeKind kind = NodeKind.Kernel;
            public DataInterface dataInterface;
            [TextArea(4, 40)] public string source = "";
            /// <summary>"key=value;key=value", e.g. "value=1,2,3" or "mask=arm".</summary>
            public string parameters = "";
            /// <summary>Kernel nodes: execution domain, e.g. "Vertex".</summary>
            public string domain = "";
            [Range(0, 1024)] public int groupSize;
            /// <summary>Variable and resource nodes: the declaration's name.</summary>
            public string reference = "";
            [Range(0, 32)] public int loopCount;
            /// <summary>Loop nodes: the other terminal's name.</summary>
            public string pair = "";
            public List<Pin> pins = new List<Pin>();
        }

        [Serializable]
        public class Link
        {
            public string fromNode, fromPin, toNode, toPin;
        }

        [Serializable]
        public class Graph
        {
            public string name = "Update";
            public GraphType type = GraphType.Update;
            public List<Node> nodes = new List<Node>();
            public List<Link> links = new List<Link>();
        }

        [Serializable]
        public class Resource
        {
            public string name;
            public ValueType type = ValueType.Float3;
            public string domain = "Vertex";
            public bool persistent;
        }

        [Serializable]
        public class Variable
        {
            public string name;
            public ValueType type = ValueType.Float;
            /// <summary>Up to 16 components.</summary>
            public float[] value = new float[1];
        }

        public List<Graph> graphs = new List<Graph> { new Graph() };
        public List<Resource> resources = new List<Resource>();
        public List<Variable> variables = new List<Variable>();
    }
}
