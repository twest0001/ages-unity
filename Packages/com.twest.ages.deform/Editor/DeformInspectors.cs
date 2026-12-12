// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Deform.Editor
{
    /// <summary>A deformer graph as data: graph, resource and variable lists, link checks and a Cook button.</summary>
    [CustomEditor(typeof(DeformGraphAsset)), CanEditMultipleObjects]
    public sealed class DeformGraphAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var graph = (DeformGraphAsset)target;
            var stats = new StatsPanel();
            void Refresh()
            {
                stats.Set("Graphs", graph.graphs.Count.ToString());
                stats.Set("Nodes", graph.graphs.Sum(g => g.nodes.Count).ToString());
                stats.Set("Links", graph.graphs.Sum(g => g.links.Count).ToString());
                stats.Set("Resources", graph.resources.Count.ToString());
                stats.Set("Variables", graph.variables.Count.ToString());
            }
            Refresh();
            body.Add(stats);
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => { foreach (var t in targets) DeformCooker.Cook((DeformGraphAsset)t); Revalidate(); })
                { text = "Cook", tooltip = "Compile the graph to a deformer program asset next to it" });
            body.Add(row);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (DeformGraphAsset)target;
            foreach (var g in asset.graphs)
            {
                var names = new HashSet<string>(g.nodes.Select(n => n.name));
                if (g.nodes.Count == 0) yield return AgesIssue.Warning($"Graph '{g.name}' has no nodes: open the graph and add nodes.", asset);
                foreach (var l in g.links)
                {
                    if (!names.Contains(l.fromNode) || !names.Contains(l.toNode))
                        yield return AgesIssue.Error($"Graph '{g.name}': link {l.fromNode}.{l.fromPin} to {l.toNode}.{l.toPin} names a node that does not exist.", asset)
                            .WithFix("Remove link", () => AgesUndo.Modify(asset, "Remove deform link", () => g.links.Remove(l)));
                }
            }
        }
    }

    /// <summary>A cooked deformer program: id, blob size and the compute shader per kernel.</summary>
    [CustomEditor(typeof(DeformerProgramAsset)), CanEditMultipleObjects]
    public sealed class DeformerProgramAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var p = (DeformerProgramAsset)target;
            var stats = new StatsPanel();
            stats.Set("Program id", p.programId.ToString("x"));
            stats.Set("Blob", p.blob == null || p.blob.Length == 0 ? "empty" : StatsPanel.Bytes(p.blob.Length),
                      p.blob == null || p.blob.Length == 0 ? AgesStatus.Warn : AgesStatus.Ok);
            stats.Set("Kernels", (p.kernels?.Length ?? 0).ToString());
            body.Add(stats);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (DeformerProgramAsset)target;
            if (p.blob == null || p.blob.Length == 0) yield return AgesIssue.Error("No program blob: reimport the deformer graph that produces this asset, then check the Console for errors.", p);
            if (p.kernels == null || p.kernels.Length == 0 || p.kernels.Any(k => !k))
                yield return AgesIssue.Error("A kernel compute shader is missing: reimport the deformer graph so its kernels are made again.", p).At("kernels");
        }
    }
}
