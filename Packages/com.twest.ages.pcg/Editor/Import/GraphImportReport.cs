// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// What the importer learned about a graph, kept next to the runtime asset for the
    /// editor tools. Editor only: nothing at run time refers to it.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed class GraphImportReport : ScriptableObject
    {
        [Serializable]
        public struct Entry
        {
            public bool error;
            /// <summary>Found by the cooker itself (the graph window repeats those checks).</summary>
            public bool local;
            public Hash128 node;
            public string message;
        }

        [Serializable]
        public struct NodeTitle
        {
            public Hash128 id;
            public int nodeIndex;
            public string title;
        }

        public Hash128 graphId;
        public List<NodeTitle> nodes = new List<NodeTitle>();
        public List<Entry> diagnostics = new List<Entry>();
        /// <summary>Attribute, tag and parameter names the graph uses, to show them in tools.</summary>
        public List<string> names = new List<string>();

        public static GraphImportReport Load(string assetPath) =>
            string.IsNullOrEmpty(assetPath)
                ? null
                : AssetDatabase.LoadAllAssetsAtPath(assetPath).OfType<GraphImportReport>().FirstOrDefault();

        static readonly Dictionary<ProceduralGraphAsset, GraphImportReport> s_Reports = new Dictionary<ProceduralGraphAsset, GraphImportReport>();

        public static GraphImportReport For(ProceduralGraphAsset graph)
        {
            if (graph == null) return null;
            // A reimport destroys the old report, which then compares equal to null.
            if (s_Reports.TryGetValue(graph, out var report) && report != null) return report;
            report = Load(AssetDatabase.GetAssetPath(graph));
            if (report != null) s_Reports[graph] = report;
            return report;
        }

        /// <summary>The title of the node at a blob index, as the graph shows it.</summary>
        public static string TitleOf(ProceduralGraphAsset graph, int nodeIndex)
        {
            var report = For(graph);
            if (report != null)
                foreach (var n in report.nodes)
                    if (n.nodeIndex == nodeIndex) return n.title;
            return $"node {nodeIndex}";
        }
    }
}
