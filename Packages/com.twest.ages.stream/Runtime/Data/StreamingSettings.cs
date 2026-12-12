// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Stream
{
    public enum GridKind
    {
        Square = 1,
        Loose = 2,
    }

    /// <summary>How cell streaming bounds are computed (AGES_STREAM_BOUNDS_*).</summary>
    public enum BoundsMode
    {
        Cell = 0,
        Content = 1,
        MinContent = 2,
    }

    public enum CellLoaderMode
    {
        Scenes = 0,
        Addressables = 1,
    }

    public enum ProxyBakeMode
    {
        Merge = 0,
        Simplify = 1,
    }

    [Serializable]
    public sealed class GridSettings
    {
        public string name = "Main";
        public GridKind kind = GridKind.Loose;
        [Min(0.01f), AgesUnit("m")] public float cellSize = 128f;
        [Min(0.01f), AgesUnit("m")] public float loadingRange = 384f;
        public Vector3 origin;
        public int priority;
        [Tooltip("Loose grids only: cells are cubes, not columns.")]
        public bool is3D;
        public bool blockOnSlow;
        public bool heightCulling;
        [Tooltip("Square grids only: levels offset by half a cell.")]
        public bool unaligned;
        public bool isProxyGrid;
        [Tooltip("Proxy grids only: the grid whose cells this one stands in for.")]
        public int proxySourceGrid = -1;
    }

    [Serializable]
    public sealed class ProxyLayerSettings
    {
        public string name = "Proxy";
        public int grid;
        [Tooltip("Proxy layer for the next level up, or -1.")]
        public int parent = -1;
        public bool spatial = true;
        public ProxyBakeMode bakeMode = ProxyBakeMode.Merge;
    }

    /// <summary>The authored settings the scene splitter reads.</summary>
    [CreateAssetMenu(menuName = "AGES/World Streaming/Streaming Settings", fileName = "StreamingSettings")]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingSettings.png")]
    public sealed class StreamingSettings : ScriptableObject
    {
        public List<GridSettings> grids = new List<GridSettings> { new GridSettings() };
        public List<ProxyLayerSettings> proxyLayers = new List<ProxyLayerSettings>();
        public int defaultGrid;
        public BoundsMode boundsMode = BoundsMode.Cell;
        [Tooltip("Cells in several layers need all of them (default: any).")]
        public bool layerLogicAll;
        public CellLoaderMode loaderMode = CellLoaderMode.Scenes;
        public string outputFolder = "Assets/StreamingCells";
    }
}
