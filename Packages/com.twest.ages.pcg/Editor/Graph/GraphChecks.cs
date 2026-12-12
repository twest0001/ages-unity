// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// The checks shown in the graph window: quick structural ones on every change, and
    /// the library's diagnostics of the last import, mapped back to their nodes.
    /// </summary>
    internal static class GraphChecks
    {
        public struct Finding
        {
            public bool Error;
            public string Message;
            public INode Node;
        }

        public static void Run(Graph graph, GraphLogger logger, bool nodesRemoved)
        {
            var findings = Structure(graph);
            // The library's findings are from the last save; a removed node's are stale.
            var report = ProceduralGraphImporter.Importing
                ? null
                : GraphImportReport.Load(GraphDatabase.GetGraphAssetPath(graph));
            if (report != null)
            {
                var byId = graph.GetNodes().ToDictionary(n => n.ID);
                foreach (var d in report.diagnostics)
                {
                    if (d.local) continue; // the structural checks above repeat those
                    byId.TryGetValue(d.node, out var node);
                    if (node == null && d.node != default && nodesRemoved) continue;
                    findings.Add(new Finding { Error = d.error, Message = d.message, Node = node });
                }
            }
            foreach (var f in findings)
            {
                var fix = Fix(graph, f);
                if (f.Error)
                {
                    if (fix != null) logger.LogError(f.Message, f.Node, fix);
                    else logger.LogError(f.Message, f.Node);
                }
                else
                {
                    if (fix != null) logger.LogWarning(f.Message, f.Node, fix);
                    else logger.LogWarning(f.Message, f.Node);
                }
            }
        }

        static GraphLogAction Fix(Graph graph, Finding f)
        {
            if (!(f.Node is PcgNode node) || !f.Message.Contains("has no mesh") && !f.Message.Contains("has no prefab"))
                return null;
            return new GraphLogAction("Remove empty entries", _ =>
            {
                graph.UndoBeginRecordGraph("Remove empty spawner entries", node);
                if (node is MeshSpawnerNode mesh) mesh.Choices.entries.RemoveAll(e => e == null || e.mesh == null);
                if (node is PrefabSpawnerNode prefab) prefab.Choices.entries.RemoveAll(e => e == null || e.prefab == null);
                graph.UndoEndRecordGraph();
            });
        }

        /// <summary>Required inputs, cycles, duplicate parameters and per-node checks.</summary>
        public static List<Finding> Structure(Graph graph)
        {
            var findings = new List<Finding>();
            var nodes = graph.GetNodes().ToList();

            var names = new HashSet<string>();
            foreach (var v in graph.GetVariables())
                if (v.VariableKind == VariableKind.Local && !names.Add(v.Name))
                    findings.Add(new Finding { Error = true, Message = $"Two graph parameters are called \"{v.Name}\"; rename one." });

            foreach (var node in nodes.OfType<PcgNode>())
            {
                if (node.Get<bool>(PcgNode.DisabledOption)) continue;
                var info = NodeCatalog.Find(node.Kind);
                if (info != null)
                    foreach (var pin in info.Pins)
                    {
                        if (pin.Output || (pin.Flags & AgesPcgGraphH.AGES_PCG_PINF_REQUIRED) == 0) continue;
                        var port = node.GetInputPortByName(pin.Label);
                        if (port != null && !port.IsConnected)
                            findings.Add(new Finding { Error = true, Node = node, Message = $"Connect \"{pin.Label}\"; the node needs it." });
                    }
                node.Check((error, message) => findings.Add(new Finding { Error = error, Message = message, Node = node }));
            }

            findings.AddRange(Cycles(nodes));
            return findings;
        }

        static IEnumerable<Finding> Cycles(List<INode> nodes)
        {
            var state = new Dictionary<INode, int>(); // 1 = on the stack, 2 = done
            var found = new List<Finding>();
            var ports = new List<IPort>();
            var stack = new List<INode>();

            void Visit(INode node)
            {
                state[node] = 1;
                stack.Add(node);
                foreach (var input in node.GetInputPorts())
                {
                    if (!input.IsConnected) continue;
                    var sources = new List<IPort>();
                    input.GetConnectedPorts(sources);
                    foreach (var source in sources)
                    {
                        var other = source.GetNode();
                        if (other == null) continue;
                        state.TryGetValue(other, out int s);
                        if (s == 0) Visit(other);
                        else if (s == 1)
                        {
                            var names = stack.Skip(stack.IndexOf(other)).Select(n => n is Node x ? x.Title : n.GetType().Name);
                            found.Add(new Finding
                            {
                                Error = true,
                                Node = other,
                                Message = "These nodes feed each other in a loop: " + string.Join(", ", names) + ".",
                            });
                        }
                    }
                }
                stack.RemoveAt(stack.Count - 1);
                state[node] = 2;
            }

            foreach (var node in nodes)
                if (!state.ContainsKey(node)) Visit(node);
            return found;
        }
    }
}
