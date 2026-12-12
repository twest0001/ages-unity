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
        public ulong key;
        public string scenePath;
        public string sceneGuid;
        public string address;
        public int grid;
        public int level;
        public Vector3Int coord;
        public int[] layers = Array.Empty<int>();
        /// <summary>AGES_STREAM_CELL_*</summary>
        public uint flags;
        /// <summary>Streaming bounds, in world space. Zero size = unknown; used by WaitUntilLoaded and editor views.</summary>
        public Bounds bounds;
    }

    /// <summary>One cooked proxy. Its index in <see cref="StreamingLayout.proxies"/> is its payload and its proxy index.</summary>
    [Serializable]
    public sealed class ProxyEntry
    {
        public int proxyCell;
        public int sourceCell;
        public int proxyLayer;
    }

    /// <summary>
    /// The generated layout: written by the splitter, never hand-edited.
    /// <see cref="cells"/> and <see cref="proxies"/> are in the cooked blob's order.
    /// </summary>
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingLayout.png")]
    public sealed class StreamingLayout : ScriptableObject
    {
        public List<GridSettings> grids = new List<GridSettings>();
        public List<StreamLayer> layers = new List<StreamLayer>();
        public List<CellEntry> cells = new List<CellEntry>();
        public List<ProxyEntry> proxies = new List<ProxyEntry>();
        [HideInInspector] public byte[] cookedLayout;
        public ulong layoutHash;
        [TextArea(3, 30)] public string splitReport;

        public bool IsCooked => cookedLayout != null && cookedLayout.Length > 0;
    }
}
