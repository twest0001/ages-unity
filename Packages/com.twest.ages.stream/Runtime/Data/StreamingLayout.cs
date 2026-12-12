// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>One cooked cell. Its index in <see cref="StreamingLayout.cells"/> is its payload and its cell index.</summary>
    [Serializable]
    public sealed class CellEntry
    {
        [Tooltip("Identifier of the cell, made from its grid, level and coordinates.")]
        public ulong key;
        [Tooltip("Path of the scene that holds the cell's content.")]
        public string scenePath;
        [Tooltip("GUID of the scene that holds the cell's content.")]
        public string sceneGuid;
        [Tooltip("Addressables address of the cell's content, when loaded with Addressables.")]
        public string address;
        [Tooltip("Index of the grid the cell belongs to.")]
        public int grid;
        [Tooltip("Level of the cell within its grid.")]
        public int level;
        [Tooltip("Cell coordinates within its grid and level.")]
        public Vector3Int coord;
        [Tooltip("Indexes of the stream layers the cell belongs to.")]
        public int[] layers = Array.Empty<int>();
        /// <summary>AGES_STREAM_CELL_*</summary>
        [Tooltip("Option flags of the cell as the streaming library defines them.")]
        public uint flags;
        /// <summary>Streaming bounds, in world space. Zero size = unknown; used by WaitUntilLoaded and editor views.</summary>
        [Tooltip("Streaming bounds, in world space. Zero size = unknown; used by WaitUntilLoaded and editor views.")]
        public Bounds bounds;
    }

    /// <summary>One cooked proxy. Its index in <see cref="StreamingLayout.proxies"/> is its payload and its proxy index.</summary>
    [Serializable]
    public sealed class ProxyEntry
    {
        [Tooltip("Index of the cell that is the proxy.")]
        public int proxyCell;
        [Tooltip("Index of the real cell the proxy stands in for.")]
        public int sourceCell;
        [Tooltip("Index of the proxy layer the proxy belongs to.")]
        public int proxyLayer;
    }

    /// <summary>
    /// The generated layout: written by the splitter, never hand-edited.
    /// <see cref="cells"/> and <see cref="proxies"/> are in the cooked blob's order.
    /// </summary>
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingLayout.png")]
    public sealed class StreamingLayout : ScriptableObject
    {
        [Tooltip("Grids the splitter made.")]
        public List<GridSettings> grids = new List<GridSettings>();
        [Tooltip("Stream layers used by the cells.")]
        public List<StreamLayer> layers = new List<StreamLayer>();
        [Tooltip("Every cell, in the order of the cooked layout.")]
        public List<CellEntry> cells = new List<CellEntry>();
        [Tooltip("Every proxy cell, in the order of the cooked layout.")]
        public List<ProxyEntry> proxies = new List<ProxyEntry>();
        [HideInInspector] public byte[] cookedLayout;
        [Tooltip("Hash of the layout, used to detect changes.")]
        public ulong layoutHash;
        [Tooltip("Notes from the last split, such as warnings about content.")]
        [TextArea(3, 30)] public string splitReport;

        public bool IsCooked => cookedLayout != null && cookedLayout.Length > 0;
    }
}
