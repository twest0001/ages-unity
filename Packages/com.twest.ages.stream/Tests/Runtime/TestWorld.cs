// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace Ages.Stream.Tests
{
    /// <summary>
    /// A hand-made layout: 3x3 cells of 10 units on a loose grid with a loading range
    /// of 8, one proxy cell holding a proxy for each, and cell 8 in the "Event" layer.
    /// The scenes under TestCells/ are built by TestCellBuilder.
    /// </summary>
    public static class TestWorld
    {
        public const string Folder = "Packages/com.twest.ages.stream/Tests/Runtime/TestCells";
        public const int Cells = 9, ProxyCell = 9, LayerCell = 8;

        public static string CellScene(int i) => $"{Folder}/Cell_{i}.unity";
        public static string ProxyScene => $"{Folder}/Proxy.unity";

        static AgesVec3 V(float x, float y, float z) => new AgesVec3 { x = x, y = y, z = z };

        public static unsafe StreamingLayout Build()
        {
            var layer = ScriptableObject.CreateInstance<StreamLayer>();
            layer.name = layer.layerName = "Event";
            layer.hideFlags = HideFlags.DontUnloadUnusedAsset;

            var grids = new[]
            {
                new AgesStreamGridDesc
                {
                    name_id = AgesCore.NameId("Main"), kind = AgesStreamH.AGES_STREAM_GRID_LOOSE, cell_size = 10f,
                    loading_range = 8f, proxy_source_grid = AgesStreamH.AGES_STREAM_NONE,
                },
                new AgesStreamGridDesc
                {
                    name_id = AgesCore.NameId("Proxy"), kind = AgesStreamH.AGES_STREAM_GRID_LOOSE, cell_size = 100f,
                    loading_range = 500f, flags = AgesStreamH.AGES_STREAM_GRID_PROXY, proxy_source_grid = 0,
                },
            };
            var layers = new[]
            {
                new AgesStreamLayerDesc
                {
                    name_id = layer.NameId, parent = AgesStreamH.AGES_STREAM_NONE,
                    initial_state = AgesStreamH.AGES_STREAM_ACTIVATED,
                },
            };

            var layout = ScriptableObject.CreateInstance<StreamingLayout>();
            layout.name = "TestLayout";
            layout.hideFlags = HideFlags.DontUnloadUnusedAsset; // survives scene changes and script reloads
            layout.grids.Add(new GridSettings { name = "Main", cellSize = 10f, loadingRange = 8f });
            layout.grids.Add(new GridSettings { name = "Proxy", cellSize = 100f, loadingRange = 500f, isProxyGrid = true, proxySourceGrid = 0 });
            layout.layers.Add(layer);

            var cells = new AgesStreamCellDesc[Cells + 1];
            for (int i = 0; i <= Cells; i++)
            {
                bool proxy = i == ProxyCell;
                int x = proxy ? 0 : i % 3, z = proxy ? 0 : i / 3;
                var min = proxy ? V(0, 0, 0) : V(x * 10, 0, z * 10);
                var max = proxy ? V(100, 10, 100) : V(x * 10 + 10, 10, z * 10 + 10);
                uint flags = AgesStreamH.AGES_STREAM_CELL_SPATIAL | AgesStreamH.AGES_STREAM_CELL_2D |
                             (proxy ? AgesStreamH.AGES_STREAM_CELL_PROXY : 0);
                var cell = new AgesStreamCellDesc
                {
                    key = (ulong)(100 + i), payload = (ulong)i, grid = proxy ? 1u : 0u, level = 0, flags = flags,
                    layer_first = 0, layer_count = i == LayerCell ? 1u : 0u,
                    bounds = new AgesStreamAabb { min = min, max = max },
                    content = new AgesStreamAabb { min = min, max = max },
                };
                cell.coord[0] = x;
                cell.coord[1] = z;
                cells[i] = cell;

                var bounds = new Bounds();
                bounds.SetMinMax(new Vector3(min.x, min.y, min.z), new Vector3(max.x, max.y, max.z));
                layout.cells.Add(new CellEntry
                {
                    key = (ulong)(100 + i), scenePath = proxy ? ProxyScene : CellScene(i), grid = proxy ? 1 : 0,
                    coord = new Vector3Int(x, z, 0), flags = flags, bounds = bounds,
                    layers = i == LayerCell ? new[] { 0 } : new int[0],
                });
            }
            var proxies = new AgesStreamProxyDesc[Cells];
            for (int i = 0; i < Cells; i++)
            {
                proxies[i] = new AgesStreamProxyDesc { payload = (ulong)i, proxy_cell = ProxyCell, source_cell = (uint)i };
                layout.proxies.Add(new ProxyEntry { proxyCell = ProxyCell, sourceCell = i });
            }

            layout.cookedLayout = StreamingNative.CookLayout(grids, layers, new uint[] { 0 }, cells, proxies);
            layout.layoutHash = StreamingNative.HashLayout(layout.cookedLayout);
            return layout;
        }

        /// <summary>A world and one source, not yet created.</summary>
        public static (StreamingWorld world, StreamingSource source) Spawn(StreamingLayout layout, Vector3 at, bool autoUpdate)
        {
            var source = new GameObject("Source").AddComponent<StreamingSource>();
            source.transform.position = at;
            var go = new GameObject("World");
            go.SetActive(false); // set the fields before OnEnable and Start
            var world = go.AddComponent<StreamingWorld>();
            world.layout = layout;
            world.autoUpdate = autoUpdate;
            world.cameraFallback = false;
            world.config.maxActivatesPerFrame = 0;
            world.executionBudgetMs = float.PositiveInfinity; // no wall-clock budget: runs must repeat exactly
            world.config.proxyWarmupFrames = 2;
            world.config.quantizeLocationMeters = 0.5f;
            go.SetActive(true);
            return (world, source);
        }

        public static string States(StreamingWorld world)
        {
            var s = new StringBuilder();
            for (int i = 0; i <= Cells; i++) s.Append((int)world.GetCellState(i));
            return s.ToString();
        }

        /// <summary>"state per cell" with `active` activated and the proxy cell in.</summary>
        public static string Expect(params int[] active)
        {
            var set = new HashSet<int>(active) { ProxyCell };
            var s = new StringBuilder();
            for (int i = 0; i <= Cells; i++) s.Append(set.Contains(i) ? '2' : '0');
            return s.ToString();
        }

        public static void Log(bool pass, string id, string detail)
        {
            Debug.Log($"{(pass ? "AGES-PASS" : "AGES-FAIL")} {id} {detail}");
            NUnit.Framework.Assert.IsTrue(pass, $"{id}: {detail}");
        }
    }
}
