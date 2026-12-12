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
        [Tooltip("Grid name shown in the editor.")]
        public string name = "Main";
        [Tooltip("Square grids are regular; loose grids hold cells as they fit the content.")]
        public GridKind kind = GridKind.Loose;
        [Tooltip("Edge length of one cell in meters; larger cells load in bigger chunks.")]
        [Min(0.01f), AgesUnit("m")] public float cellSize = 128f;
        [Tooltip("Distance in meters around a source within which this grid's cells are loaded.")]
        [Min(0.01f), AgesUnit("m")] public float loadingRange = 384f;
        [Tooltip("World position in meters where the grid's cells start.")]
        public Vector3 origin;
        [Tooltip("When grids compete for loading, higher priority streams first.")]
        public int priority;
        [Tooltip("Loose grids only: cells are cubes, not columns.")]
        public bool is3D;
        [Tooltip("Cells of this grid that a source needs critically may hold back the game while loading.")]
        public bool blockOnSlow;
        [Tooltip("Cull cells by height as well as by distance to the source.")]
        public bool heightCulling;
        [Tooltip("Square grids only: levels offset by half a cell.")]
        public bool unaligned;
        [Tooltip("This grid holds proxy cells that stand in for another grid's cells.")]
        public bool isProxyGrid;
        [Tooltip("Proxy grids only: the grid whose cells this one stands in for.")]
        public int proxySourceGrid = -1;
    }

    [Serializable]
    public sealed class ProxyLayerSettings
    {
        [Tooltip("Proxy layer name.")]
        public string name = "Proxy";
        [Tooltip("Index of the grid this proxy layer is built on.")]
        public int grid;
        [Tooltip("Proxy layer for the next level up, or -1.")]
        public int parent = -1;
        [Tooltip("Proxies are tested against sources by range; off keeps them always loaded.")]
        public bool spatial = true;
        [Tooltip("How proxies are made: merge the meshes or simplify them.")]
        public ProxyBakeMode bakeMode = ProxyBakeMode.Merge;
    }

    /// <summary>The authored settings the scene splitter reads.</summary>
    [CreateAssetMenu(menuName = "AGES/World Streaming/Streaming Settings", fileName = "StreamingSettings")]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingSettings.png")]
    public sealed class StreamingSettings : ScriptableObject
    {
        [Tooltip("Grids that divide the world into cells.")]
        public List<GridSettings> grids = new List<GridSettings> { new GridSettings() };
        [Tooltip("Layers that group the proxy cells.")]
        public List<ProxyLayerSettings> proxyLayers = new List<ProxyLayerSettings>();
        [Tooltip("Index of the grid that content without another assignment goes into.")]
        public int defaultGrid;
        [Tooltip("How a cell's streaming bounds are computed: the cell, its content, or the smaller of the two.")]
        public BoundsMode boundsMode = BoundsMode.Cell;
        [Tooltip("Cells in several layers need all of them (default: any).")]
        public bool layerLogicAll;
        [Tooltip("Load cell content as scenes or as Addressables.")]
        public CellLoaderMode loaderMode = CellLoaderMode.Scenes;
        [Tooltip("Folder where the splitter writes the cell scenes.")]
        public string outputFolder = "Assets/StreamingCells";
    }
}
