// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>A problem found while cooking, on a node or on the whole graph.</summary>
    internal sealed class CookIssue
    {
        public bool Error;
        public string Message;
        public Hash128 NodeId;
        /// <summary>The node object, while the graph is loaded (for markers).</summary>
        public INode Node;
    }

    /// <summary>Everything cooking one graph produces.</summary>
    internal sealed class CookResult
    {
        public byte[] Blob;
        public readonly List<ProceduralGraphAsset.MeshEntry> Meshes = new List<ProceduralGraphAsset.MeshEntry>();
        public readonly List<ProceduralGraphAsset.PrefabEntry> Prefabs = new List<ProceduralGraphAsset.PrefabEntry>();
        public readonly List<ProceduralGraphAsset.NodeMapEntry> Nodes = new List<ProceduralGraphAsset.NodeMapEntry>();
        public readonly List<GraphImportReport.NodeTitle> Titles = new List<GraphImportReport.NodeTitle>();
        public readonly List<ProceduralGraphAsset.ParameterInfo> Parameters = new List<ProceduralGraphAsset.ParameterInfo>();
        /// <summary>Graphs this one uses, which must be registered before it.</summary>
        public readonly List<ProceduralGraphAsset> Subgraphs = new List<ProceduralGraphAsset>();
        public readonly List<CookIssue> Issues = new List<CookIssue>();
        /// <summary>Asset paths the cooked data depends on.</summary>
        public readonly HashSet<string> Dependencies = new HashSet<string>();
        /// <summary>Attribute and tag names used by settings, so tools can show them.</summary>
        public readonly HashSet<string> Names = new HashSet<string>();

        public int ErrorCount
        {
            get
            {
                int n = 0;
                foreach (var i in Issues)
                    if (i.Error) n++;
                return n;
            }
        }
    }
}
