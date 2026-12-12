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
    [UnityEngine.Icon("Packages/com.twest.ages.deform/Editor/Icons/AgesDeformAsset.png")]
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
            [Tooltip("Interface pins: the function name, e.g. \"ReadPosition\".")]
            public string name;
            [Tooltip("True for an output pin of the node, false for an input pin.")]
            public bool output;
            [Tooltip("Data type that flows through this pin.")]
            public ValueType type = ValueType.Float3;
            /// <summary>Data domain, e.g. "Vertex"; empty for a single value.</summary>
            [Tooltip("Data domain, e.g. \"Vertex\"; empty for a single value.")]
            public string domain = "";
            [Tooltip("How an output pin combines its value with data already there: set, add, minimum or maximum.")]
            public WriteMode writeMode;
        }

        [Serializable]
        public class Node
        {
            [Tooltip("Node name; links and loop pairs refer to it, and it must be unique within the graph.")]
            public string name;
            [Tooltip("What the node is: a compute kernel, a data interface, a constant, a variable, a resource or a loop end.")]
            public NodeKind kind = NodeKind.Kernel;
            [Tooltip("Which mesh or scene data an interface node reads or writes.")]
            public DataInterface dataInterface;
            [Tooltip("Compute kernel source code, for kernel nodes.")]
            [TextArea(4, 40)] public string source = "";
            /// <summary>"key=value;key=value", e.g. "value=1,2,3" or "mask=arm".</summary>
            [Tooltip("\"key=value;key=value\", e.g. \"value=1,2,3\" or \"mask=arm\".")]
            public string parameters = "";
            /// <summary>Kernel nodes: execution domain, e.g. "Vertex".</summary>
            [Tooltip("Kernel nodes: execution domain, e.g. \"Vertex\".")]
            public string domain = "";
            [Tooltip("Threads per group for a kernel node; 0 lets the system choose.")]
            [Range(0, 1024)] public int groupSize;
            /// <summary>Variable and resource nodes: the declaration's name.</summary>
            [Tooltip("Variable and resource nodes: the declaration's name.")]
            public string reference = "";
            [Tooltip("How many times a loop node repeats its body, up to 32.")]
            [Range(0, 32)] public int loopCount;
            /// <summary>Loop nodes: the other terminal's name.</summary>
            [Tooltip("Loop nodes: the other terminal's name.")]
            public string pair = "";
            [Tooltip("Input and output pins of the node.")]
            public List<Pin> pins = new List<Pin>();
        }

        [Serializable]
        public class Link
        {
            [Tooltip("Names of the source node and pin, then the target node and pin, of this link.")]
            public string fromNode, fromPin, toNode, toPin;
        }

        [Serializable]
        public class Graph
        {
            [Tooltip("Graph name.")]
            public string name = "Update";
            [Tooltip("When the graph runs: once at setup, every update, or when triggered.")]
            public GraphType type = GraphType.Update;
            [Tooltip("Nodes in this graph.")]
            public List<Node> nodes = new List<Node>();
            [Tooltip("Connections between node pins in this graph.")]
            public List<Link> links = new List<Link>();
        }

        [Serializable]
        public class Resource
        {
            [Tooltip("Resource name that resource nodes refer to.")]
            public string name;
            [Tooltip("Data type stored per element of the resource.")]
            public ValueType type = ValueType.Float3;
            [Tooltip("Which elements the resource has one value for, such as Vertex.")]
            public string domain = "Vertex";
            [Tooltip("Keep the contents between updates instead of clearing them each time.")]
            public bool persistent;
        }

        [Serializable]
        public class Variable
        {
            [Tooltip("Variable name that variable nodes refer to.")]
            public string name;
            [Tooltip("Data type of the variable.")]
            public ValueType type = ValueType.Float;
            /// <summary>Up to 16 components.</summary>
            [Tooltip("Up to 16 components.")]
            public float[] value = new float[1];
        }

        /// <summary>Cook the graph again whenever it is saved or imported (editor only; the program lands in a Generated folder beside it).</summary>
        [Tooltip("Cook the graph again whenever it is saved or imported. The cooked program is written to a Generated folder beside the graph.")]
        public bool cookOnImport = true;

        [Tooltip("Graphs in this asset, run by their type.")]
        public List<Graph> graphs = new List<Graph> { new Graph() };
        [Tooltip("Buffers the graphs can read and write.")]
        public List<Resource> resources = new List<Resource>();
        [Tooltip("Values the graphs read that can change at runtime.")]
        public List<Variable> variables = new List<Variable>();
    }
}
