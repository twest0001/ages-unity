// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Checks of the authoring assets and components, shared by the inspectors, the
    /// splitter and Tools > AGES > World Streaming > Validate All.
    /// </summary>
    public static class StreamingValidation
    {
        public static IEnumerable<AgesIssue> Settings(StreamingSettings s)
        {
            if (s.grids.Count == 0)
            {
                yield return AgesIssue.Error("Add at least one grid.", s)
                    .WithFix("Add grid", () => AgesUndo.Modify(s, "Add Grid", () => s.grids.Add(new GridSettings())));
                yield break;
            }
            if (s.grids.Count > 64) yield return AgesIssue.Error("A world has at most 64 grids.", s);
            var names = new HashSet<string>();
            for (int i = 0; i < s.grids.Count; i++)
            {
                var g = s.grids[i];
                string at = $"grids.Array.data[{i}]";
                if (string.IsNullOrWhiteSpace(g.name))
                    yield return AgesIssue.Error($"Grid {i} has no name.", s).At(at);
                else if (!names.Add(g.name))
                    yield return AgesIssue.Error($"Two grids are named '{g.name}'.", s).At(at);
                if (!(g.cellSize > 0) || !(g.loadingRange > 0))
                    yield return AgesIssue.Error($"Grid '{g.name}' needs a cell size and a loading range above 0.", s).At(at);
                if (g.isProxyGrid && (g.proxySourceGrid < 0 || g.proxySourceGrid >= s.grids.Count || g.proxySourceGrid == i))
                    yield return AgesIssue.Error($"Proxy grid '{g.name}' needs a source grid.", s).At(at);
                else if (g.isProxyGrid && g.loadingRange <= s.grids[g.proxySourceGrid].loadingRange)
                    yield return AgesIssue.Warning(
                        $"Proxy grid '{g.name}' has no longer range than '{s.grids[g.proxySourceGrid].name}', so its proxies are never seen.", s).At(at);
            }
            int def = s.defaultGrid;
            if (def < 0 || def >= s.grids.Count || s.grids[def].isProxyGrid)
                yield return AgesIssue.Error("The default grid must be a grid that is not a proxy grid.", s).At("defaultGrid")
                    .WithFix("Use the first", () => AgesUndo.Modify(s, "Set Default Grid",
                        () => s.defaultGrid = Mathf.Max(0, s.grids.FindIndex(g => !g.isProxyGrid))));
            for (int i = 0; i < s.proxyLayers.Count; i++)
            {
                var p = s.proxyLayers[i];
                string at = $"proxyLayers.Array.data[{i}]";
                if (p.grid < 0 || p.grid >= s.grids.Count || !s.grids[p.grid].isProxyGrid)
                    yield return AgesIssue.Error($"Proxy layer '{p.name}' must use a proxy grid.", s).At(at);
                if (p.parent >= s.proxyLayers.Count || p.parent == i)
                    yield return AgesIssue.Error($"Proxy layer '{p.name}' has an invalid parent.", s).At(at);
                if (p.bakeMode == ProxyBakeMode.Simplify)
                    yield return AgesIssue.Warning($"Proxy layer '{p.name}': Simplify mode is not available yet; Merge is used.", s)
                        .At(at).WithFix("Use Merge", () => AgesUndo.Modify(s, "Set Bake Mode", () => p.bakeMode = ProxyBakeMode.Merge));
            }
            if (!s.outputFolder.StartsWith("Assets/"))
                yield return AgesIssue.Error("The output folder must be under Assets/.", s).At("outputFolder");
        }

        public static IEnumerable<AgesIssue> Layer(StreamLayer layer)
        {
            if (string.IsNullOrWhiteSpace(layer.layerName))
                yield return AgesIssue.Error("The layer needs a name.", layer).At("layerName")
                    .WithFix("Use the asset name", () => AgesUndo.Modify(layer, "Name Layer", () => layer.layerName = layer.name));
            var seen = new HashSet<StreamLayer> { layer };
            for (var p = layer.parent; p != null; p = p.parent)
                if (!seen.Add(p))
                {
                    yield return AgesIssue.Error("The layer is its own ancestor.", layer).At("parent")
                        .WithFix("Clear parent", () => AgesUndo.Modify(layer, "Clear Layer Parent", () => layer.parent = null));
                    break;
                }
        }

        public static IEnumerable<AgesIssue> Component(Component c)
        {
            if (c is StreamLayerMember m)
            {
                if (m.layers.Count == 0)
                    yield return AgesIssue.Warning("No layers: the object streams like any other.", c);
                if (m.layers.Any(l => l == null))
                    yield return AgesIssue.Error("The list has an empty entry.", c).At("layers")
                        .WithFix("Remove empty", () => AgesUndo.Modify(m, "Remove Empty Layers", () => m.layers.RemoveAll(l => l == null)));
            }
            if (c is StreamGridOverride o && o.grid < -1)
                yield return AgesIssue.Error("Grid is a grid index, or -1 for the default grid.", c).At("grid")
                    .WithFix("Use default", () => AgesUndo.Modify(o, "Set Grid", () => o.grid = -1));
        }
    }
}
