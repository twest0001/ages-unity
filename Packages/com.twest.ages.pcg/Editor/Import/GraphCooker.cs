// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using Unity.Mathematics;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>Walks the nodes and wires of a procedural graph and writes the cooked blob.</summary>
    internal static class GraphCooker
    {
        /// <param name="subgraph">The imported asset of a subgraph node's graph, or null if it has none yet.</param>
        public static CookResult Cook(Graph graph, string name, Func<ISubgraphNode, ProceduralGraphAsset> subgraph)
        {
            var result = new CookResult();
            var builder = new GraphBlobBuilder(name) { GraphUid = Uid(graph.ID) };
            var cook = new GraphCook(builder, result);
            var index = new Dictionary<INode, int>();
            var nodes = graph.GetNodes().ToList();

            Parameters(graph, cook);

            foreach (var node in nodes)
            {
                if (node is PcgNode pcg) AddNode(cook, pcg, index);
                else if (node is ISubgraphNode sub) AddSubgraph(cook, sub, subgraph, index);
            }

            var parameterNodes = new Dictionary<string, int>();
            foreach (var node in nodes)
            {
                if (node is PcgNode pcg) WireNode(cook, pcg, index, parameterNodes);
                else if (node is ISubgraphNode sub && index.TryGetValue((INode)sub, out int at))
                    foreach (var port in ((INode)sub).GetInputPorts())
                        Wire(cook, port, at, AgesPcgNodesH.AGES_PCG_LABEL_IN, index, parameterNodes);
                else if (node is IVariableNode variable && variable.Variable.VariableKind == VariableKind.Output)
                    foreach (var port in ((INode)variable).GetInputPorts())
                        Wire(cook, port, builder.Output, AgesPcgNodesH.AGES_PCG_LABEL_IN, index, parameterNodes);
            }

            try { result.Blob = builder.Build(); }
            catch (Exception e)
            {
                result.Issues.Add(new CookIssue { Error = true, Message = "Cooking failed: " + e.Message });
            }
            return result;
        }

        public static uint4 Uid(Hash128 id)
        {
            string hex = id.ToString().PadLeft(32, '0');
            uint Part(int i) => Convert.ToUInt32(hex.Substring(i * 8, 8), 16);
            return new uint4(Part(0), Part(1), Part(2), Part(3));
        }

        static void Parameters(Graph graph, GraphCook cook)
        {
            var seen = new HashSet<string>();
            foreach (var v in graph.GetVariables())
            {
                if (v.VariableKind != VariableKind.Local) continue;
                if (!seen.Add(v.Name))
                {
                    cook.Error($"Two graph parameters are called \"{v.Name}\"; rename one.");
                    continue;
                }
                var info = new ProceduralGraphAsset.ParameterInfo { name = v.Name };
                var b = cook.Builder;
                cook.Result.Names.Add(v.Name);
                if (v.DataType == typeof(float))
                {
                    v.TryGetDefaultValue(out float f);
                    b.AddParameter(v.Name, f);
                    info.type = AgesPcgH.AGES_PCG_ATTR_F32;
                    info.number = new Vector4(f, 0);
                }
                else if (v.DataType == typeof(int))
                {
                    v.TryGetDefaultValue(out int i);
                    b.AddParameter(v.Name, i);
                    info.type = AgesPcgH.AGES_PCG_ATTR_I32;
                    info.number = new Vector4(i, 0);
                }
                else if (v.DataType == typeof(bool))
                {
                    v.TryGetDefaultValue(out bool flag);
                    b.AddParameter(v.Name, flag);
                    info.type = AgesPcgH.AGES_PCG_ATTR_BOOL;
                    info.number = new Vector4(flag ? 1 : 0, 0);
                }
                else if (v.DataType == typeof(Vector3))
                {
                    v.TryGetDefaultValue(out Vector3 vec);
                    b.AddParameter(v.Name, vec);
                    info.type = AgesPcgH.AGES_PCG_ATTR_VEC3;
                    info.number = vec;
                }
                else if (v.DataType == typeof(string))
                {
                    v.TryGetDefaultValue(out string s);
                    b.AddParameter(v.Name, s);
                    info.type = AgesPcgH.AGES_PCG_ATTR_STRING;
                    info.text = s ?? "";
                }
                else
                {
                    cook.Warning($"Parameter \"{v.Name}\" has a data type; only values can be parameters.");
                    continue;
                }
                cook.Result.Parameters.Add(info);
            }
        }

        static void Map(GraphCook cook, INode node, int index)
        {
            cook.Result.Nodes.Add(new ProceduralGraphAsset.NodeMapEntry { id = node.ID, nodeIndex = index });
            string title = string.IsNullOrEmpty(node.Title) && node is PcgNode pcg ? pcg.KindTitle : node.Title;
            cook.Result.Titles.Add(new GraphImportReport.NodeTitle { id = node.ID, nodeIndex = index, title = title });
        }

        static void AddNode(GraphCook cook, PcgNode node, Dictionary<INode, int> index)
        {
            var builder = cook.Builder;
            int at;
            if (node.Kind == AgesPcgNodesH.AGES_PCG_NODE_INPUT) at = builder.Input;
            else if (node.Kind == AgesPcgNodesH.AGES_PCG_NODE_OUTPUT) at = builder.Output;
            else
            {
                uint flags = (node.Get<bool>(PcgNode.DisabledOption) ? AgesPcgGraphH.AGES_PCG_NODEF_DISABLED : 0) |
                             (node.Get<bool>(PcgNode.DebugOption) ? AgesPcgGraphH.AGES_PCG_NODEF_DEBUG : 0);
                int? seed = node.UsesSeed ? node.Get<int>(PcgNode.SeedOption) : (int?)null;
                string title = node.Title != node.KindTitle ? node.Title : null;
                at = builder.AddNode(node.Kind, seed, flags, title);
            }
            index[node] = at;
            builder.SetUid(at, Uid(node.ID));
            Map(cook, node, at);
            cook.Index = at;
            cook.Node = node;
            node.Write(cook);
            node.Check((error, message) =>
            {
                if (error) cook.Error(message);
                else cook.Warning(message);
            });
            cook.Node = null;
        }

        static void AddSubgraph(GraphCook cook, ISubgraphNode node, Func<ISubgraphNode, ProceduralGraphAsset> resolve,
                                Dictionary<INode, int> index)
        {
            var asset = resolve?.Invoke(node);
            int at = cook.Builder.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SUBGRAPH);
            index[(INode)node] = at;
            cook.Builder.SetUid(at, Uid(((INode)node).ID));
            Map(cook, (INode)node, at);
            cook.Builder.AddPin(at, AgesPcgNodesH.AGES_PCG_LABEL_IN, false, AgesPcgH.AGES_PCG_DATA_ANY);
            cook.Builder.AddPin(at, AgesPcgNodesH.AGES_PCG_LABEL_OUT, true, AgesPcgH.AGES_PCG_DATA_ANY);
            var graph = node.GetSubgraph();
            if (graph != null)
            {
                int inputs = graph.GetVariables().Count(v => v.VariableKind == VariableKind.Input);
                int outputs = graph.GetVariables().Count(v => v.VariableKind == VariableKind.Output);
                if (inputs > 1 || outputs > 1)
                    cook.Result.Issues.Add(new CookIssue
                    {
                        Error = false,
                        Node = (INode)node,
                        NodeId = ((INode)node).ID,
                        Message = "A subgraph takes one data input and gives one output; extra ones are merged.",
                    });
            }
            if (asset == null)
            {
                cook.Result.Issues.Add(new CookIssue
                {
                    Error = true,
                    Node = (INode)node,
                    NodeId = ((INode)node).ID,
                    Message = "The subgraph has not been imported yet; reimport this graph.",
                });
                return;
            }
            cook.Builder.SetSettings(at, new AgesPcgSubgraphSettings { graph_asset_id = asset.assetId });
            if (!cook.Result.Subgraphs.Contains(asset)) cook.Result.Subgraphs.Add(asset);
        }

        static void WireNode(GraphCook cook, PcgNode node, Dictionary<INode, int> index, Dictionary<string, int> parameters)
        {
            int at = index[node];
            cook.Node = node;
            foreach (var port in node.GetInputPorts())
            {
                if (!port.IsConnected) continue;
                if (!port.Name.StartsWith(PcgNode.OverridePrefix, StringComparison.Ordinal))
                {
                    Wire(cook, port, at, port.Name, index, parameters);
                    continue;
                }
                // A constant is folded into the settings (GraphCook.Value); anything else is wired.
                if (port.FirstConnectedPort.GetNode() is IConstantNode) continue;
                string field = port.Name.Substring(PcgNode.OverridePrefix.Length);
                var info = node.Overrides.FirstOrDefault(o => o.Field == field);
                if (info.Field == null) continue;
                cook.Builder.AddOverridePin(at, info.Label, info.Offset);
                Wire(cook, port, at, info.Label, index, parameters);
            }
            cook.Node = null;
        }

        /// <summary>Connects every wire into <paramref name="port"/> to pin <paramref name="pin"/> of node `to`.</summary>
        static void Wire(GraphCook cook, IPort port, int to, string pin, Dictionary<INode, int> index,
                         Dictionary<string, int> parameters)
        {
            if (!port.IsConnected) return;
            var sources = new List<IPort>();
            port.GetConnectedPorts(sources);
            foreach (var source in sources)
            {
                var node = source.GetNode();
                int from;
                string label;
                if (node is PcgNode pcg && index.TryGetValue(pcg, out from)) label = source.Name;
                else if (node is ISubgraphNode && index.TryGetValue(node, out from)) label = AgesPcgNodesH.AGES_PCG_LABEL_OUT;
                else if (node is IVariableNode variable)
                {
                    if (variable.Variable.VariableKind == VariableKind.Input)
                    {
                        from = cook.Builder.Input;
                        label = AgesPcgNodesH.AGES_PCG_LABEL_IN;
                    }
                    else
                    {
                        from = ParameterNode(cook, variable.Variable.Name, parameters);
                        label = AgesPcgNodesH.AGES_PCG_LABEL_OUT;
                    }
                }
                else
                {
                    cook.Error("A constant node can only drive a setting's override pin; use a graph parameter here.");
                    continue;
                }
                try { cook.Builder.Connect(from, label, to, pin); }
                catch (ArgumentException e) { cook.Error(e.Message); }
            }
        }

        static int ParameterNode(GraphCook cook, string name, Dictionary<string, int> parameters)
        {
            if (parameters.TryGetValue(name, out int at)) return at;
            var settings = new AgesPcgGetParamSettings { param_name = cook.NameId(name) };
            at = cook.Builder.AddNode(AgesPcgNodesH.AGES_PCG_NODE_GET_PARAM, settings, title: name);
            parameters[name] = at;
            return at;
        }
    }
}
