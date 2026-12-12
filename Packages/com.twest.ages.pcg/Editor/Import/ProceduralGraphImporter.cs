// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// Cooks a *.procgraph into a <see cref="ProceduralGraphAsset"/> (the main object)
    /// plus an editor-only import report. Local subgraphs become sub-assets.
    /// </summary>
    [ScriptedImporter(Version, ProceduralGraph.AssetExtension, importQueueOffset: 1100)] // after meshes and prefabs
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed class ProceduralGraphImporter : ScriptedImporter
    {
        const int Version = 1;
        const int MaxDepth = 8;

        /// <summary>True during an import: the asset being imported must not be loaded then.</summary>
        public static bool Importing { get; private set; }

        public override void OnImportAsset(AssetImportContext ctx)
        {
            Importing = true;
            try { Import(ctx); }
            finally { Importing = false; }
        }

        static void Import(AssetImportContext ctx)
        {
            var graph = GraphDatabase.LoadGraphForImporter<ProceduralGraph>(ctx.assetPath);
            if (graph == null)
            {
                ctx.LogImportError($"{ctx.assetPath} is not a procedural graph.");
                return;
            }
            // A change in the cooker's code or the library's headers reimports every graph.
            ctx.DependsOnCustomDependency(DependencyName);

            ulong id = AssetId(AssetDatabase.AssetPathToGUID(ctx.assetPath));
            string name = System.IO.Path.GetFileNameWithoutExtension(ctx.assetPath);
            var report = ScriptableObject.CreateInstance<GraphImportReport>();
            report.name = "Import report";
            report.hideFlags = HideFlags.HideInHierarchy;
            report.graphId = graph.ID;

            var asset = Build(ctx, graph, name, id, report, 0);
            var icon = AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralGraph.png");
            ctx.AddObjectToAsset("graph", asset, icon);
            ctx.AddObjectToAsset("report", report);
            ctx.SetMainObject(asset);

            // A broken graph still imports (nodes with errors are culled), so warn, don't fail.
            foreach (var d in report.diagnostics)
                ctx.LogImportWarning($"{name}: {d.message}", asset);
        }

        const string DependencyName = "ages-pcg-cooker";

        [InitializeOnLoadMethod]
        static void RegisterDependency() =>
            EditorApplication.delayCall += () => AssetDatabase.RegisterCustomDependency(
                DependencyName, Hash128.Compute(Version + AgesPcgNodesH.HeaderSha256 + AgesPcgGraphH.HeaderSha256));

        /// <summary>Stable across machines: from the asset's GUID, never 0.</summary>
        public static ulong AssetId(string key)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in key) h = unchecked((h ^ c) * 1099511628211UL);
            return h | 1UL << 41;
        }

        static ProceduralGraphAsset Build(AssetImportContext ctx, Graph graph, string name, ulong id,
                                          GraphImportReport report, int depth)
        {
            var asset = ScriptableObject.CreateInstance<ProceduralGraphAsset>();
            asset.name = name;
            asset.assetId = id;

            var cooked = GraphCooker.Cook(graph, name, node => Subgraph(ctx, node, name, id, report, depth));
            asset.blob = cooked.Blob;
            asset.meshes = cooked.Meshes.ToArray();
            asset.prefabs = cooked.Prefabs.ToArray();
            asset.nodes = cooked.Nodes.ToArray();
            asset.parameters = cooked.Parameters.ToArray();
            asset.subgraphs = cooked.Subgraphs.ToArray();

            foreach (var path in cooked.Dependencies)
                if (path != ctx.assetPath) ctx.DependsOnArtifact(path);

            var issues = new List<(CookIssue issue, bool local)>();
            issues.AddRange(cooked.Issues.Select(i => (i, true)));
            issues.AddRange(GraphChecks.Structure(graph).Select(f => (new CookIssue
            {
                Error = f.Error,
                Message = f.Message,
                NodeId = f.Node?.ID ?? default,
            }, true)));
            if (cooked.Blob != null)
            {
                var nodeIds = new Hash128[cooked.Blob.Length == 0 ? 0 : 4096];
                foreach (var entry in cooked.Nodes)
                    if (entry.nodeIndex >= 0 && entry.nodeIndex < nodeIds.Length) nodeIds[entry.nodeIndex] = entry.id;
                issues.AddRange(NativeValidation.Diagnose(cooked, nodeIds).Select(i => (i, false)));
            }

            var seen = new HashSet<(Hash128, string)>(report.diagnostics.Select(d => (d.node, d.message)));
            foreach (var (issue, local) in issues)
                if (seen.Add((issue.NodeId, issue.Message)))
                    report.diagnostics.Add(new GraphImportReport.Entry
                    {
                        error = issue.Error,
                        local = local,
                        node = issue.NodeId,
                        message = depth == 0 ? issue.Message : $"{name}: {issue.Message}",
                    });
            if (depth == 0) report.nodes = cooked.Titles;
            foreach (var text in cooked.Names)
                if (!report.names.Contains(text)) report.names.Add(text);
            return asset;
        }

        /// <summary>The asset of a subgraph node: another file's import, or a sub-asset for a local one.</summary>
        static ProceduralGraphAsset Subgraph(AssetImportContext ctx, ISubgraphNode node, string parent, ulong parentId,
                                             GraphImportReport report, int depth)
        {
            var graph = node.GetSubgraph();
            if (graph == null || depth >= MaxDepth) return null;
            string path = GraphDatabase.GetGraphAssetPath(graph);
            if (!string.IsNullOrEmpty(path) && path != ctx.assetPath)
            {
                ctx.DependsOnArtifact(path);
                return AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
            }
            string key = ((INode)node).ID.ToString();
            ulong id = AssetId(parentId + "/" + key);
            var asset = Build(ctx, graph, $"{parent} / {graph.Name}", id, report, depth + 1);
            ctx.AddObjectToAsset("sub-" + key, asset);
            return asset;
        }
    }
}
