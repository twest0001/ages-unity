// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Stream.Editor;

namespace Ages.Stream.Tests
{
    /// <summary>
    /// Test double for generate / layout_cook: uniform loose-grid placement, reference
    /// clusters and one proxy per source cell. Only what the splitter needs; the real
    /// rules are the native library's.
    /// </summary>
    internal sealed unsafe class ManagedSplitBackend : ISplitBackend
    {
        public StreamGenerateOutput Generate(StreamGenerateInput input)
        {
            int n = input.objects.Length;
            var parent = Enumerable.Range(0, n).ToArray();
            int Find(int i) => parent[i] == i ? i : parent[i] = Find(parent[i]);
            foreach (var r in input.references) parent[Math.Max(Find((int)r.from), Find((int)r.to))] = Math.Min(Find((int)r.from), Find((int)r.to));

            var cells = new SortedDictionary<(int grid, int level, int x, int z, string layers), List<int>>();
            var layerSets = new Dictionary<string, uint[]>();
            var objectKeys = new (int, int, int, int, string)[n];
            var clusterIds = new Dictionary<int, uint>();
            foreach (var cluster in Enumerable.Range(0, n).GroupBy(Find).OrderBy(g => g.Key))
            {
                var first = input.objects[cluster.Key];
                var min = first.bounds.min;
                var max = first.bounds.max;
                bool spatial = true;
                foreach (int i in cluster)
                {
                    var o = input.objects[i];
                    spatial &= (o.flags & AgesStreamH.AGES_STREAM_OBJ_SPATIAL) != 0;
                    min.x = Math.Min(min.x, o.bounds.min.x); min.z = Math.Min(min.z, o.bounds.min.z);
                    max.x = Math.Max(max.x, o.bounds.max.x); max.z = Math.Max(max.z, o.bounds.max.z);
                }
                var grid = input.grids[(int)first.grid];
                var set = new uint[first.layer_count];
                for (int i = 0; i < set.Length; i++) set[i] = input.layerIndices[first.layer_first + i];
                string setKey = string.Join(",", set);
                layerSets[setKey] = set;
                var key = spatial
                    ? Place((int)first.grid, grid, (min.x + max.x) * 0.5f, (min.z + max.z) * 0.5f,
                            Math.Max(max.x - min.x, max.z - min.z), setKey)
                    : ((int)first.grid, int.MaxValue, 0, 0, setKey);
                if (!cells.TryGetValue(key, out var members)) cells[key] = members = new List<int>();
                members.AddRange(cluster);
                clusterIds[cluster.Key] = (uint)clusterIds.Count;
                foreach (int i in cluster) objectKeys[i] = key;
            }

            // Proxy cells: one per (proxy grid cell) of each source cell with proxied objects.
            var proxies = new List<((int, int, int, int, string) source, (int, int, int, int, string) holder, uint layer)>();
            for (uint layer = 0; layer < input.proxyLayers.Length; layer++)
            {
                var proxyLayer = input.proxyLayers[layer];
                foreach (var cell in cells.Where(c => c.Key.level != int.MaxValue && c.Value.Any(i => input.objects[i].proxy_layer == layer)).ToList())
                {
                    var from = input.grids[cell.Key.grid];
                    float size = from.cell_size * (1 << cell.Key.level);
                    var holder = Place((int)proxyLayer.grid, input.grids[(int)proxyLayer.grid],
                                       from.origin.x + (cell.Key.x + 0.5f) * size, from.origin.z + (cell.Key.z + 0.5f) * size, 0, cell.Key.layers);
                    if (!cells.ContainsKey(holder)) cells[holder] = new List<int>();
                    proxies.Add((cell.Key, holder, layer));
                }
            }

            var order = cells.Keys.ToList();
            var output = new StreamGenerateOutput { clusterCount = clusterIds.Count };
            var indices = new List<uint>();
            output.cells = new AgesStreamCellDesc[order.Count];
            for (int c = 0; c < order.Count; c++)
            {
                var k = order[c];
                var grid = input.grids[k.grid];
                var desc = new AgesStreamCellDesc
                {
                    key = Key(k.grid, k.level, k.x, k.z, k.layers),
                    grid = (uint)k.grid, level = k.level,
                    layer_first = (uint)indices.Count, layer_count = (uint)layerSets[k.layers].Length,
                    flags = k.level == int.MaxValue
                        ? AgesStreamH.AGES_STREAM_CELL_ALWAYS_LOADED
                        : AgesStreamH.AGES_STREAM_CELL_SPATIAL | AgesStreamH.AGES_STREAM_CELL_2D |
                          ((grid.flags & AgesStreamH.AGES_STREAM_GRID_PROXY) != 0 ? AgesStreamH.AGES_STREAM_CELL_PROXY : 0),
                };
                desc.coord[0] = k.x;
                desc.coord[1] = k.z;
                if (k.level != int.MaxValue)
                {
                    float size = grid.cell_size * (1 << k.level);
                    desc.bounds.min = new AgesVec3 { x = grid.origin.x + k.x * size, y = -1000, z = grid.origin.z + k.z * size };
                    desc.bounds.max = new AgesVec3 { x = desc.bounds.min.x + size, y = 1000, z = desc.bounds.min.z + size };
                    desc.content = desc.bounds;
                }
                indices.AddRange(layerSets[k.layers]);
                output.cells[c] = desc;
            }
            output.layerIndices = indices.ToArray();
            output.objectCells = objectKeys.Select(k => (uint)order.IndexOf(k)).ToArray();
            output.objectClusters = Enumerable.Range(0, n).Select(i => clusterIds[Find(i)]).ToArray();
            output.proxies = proxies.Select(p => new AgesStreamProxyDesc
            {
                proxy_cell = (uint)order.IndexOf(p.holder), source_cell = (uint)order.IndexOf(p.source), proxy_layer = p.layer,
            }).ToArray();
            return output;
        }

        static (int, int, int, int, string) Place(int index, AgesStreamGridDesc grid, float x, float z, float size, string layers)
        {
            int level = 0;
            while (grid.cell_size * (1 << level) < size && level < 30) level++;
            float cell = grid.cell_size * (1 << level);
            return (index, level, (int)Math.Floor((x - grid.origin.x) / cell), (int)Math.Floor((z - grid.origin.z) / cell), layers);
        }

        static ulong Key(int grid, int level, int x, int z, string layers)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in $"{grid}/{level}/{x}/{z}/{layers}") h = unchecked((h ^ c) * 1099511628211UL);
            return h;
        }

        public byte[] Cook(AgesStreamGridDesc[] grids, AgesStreamLayerDesc[] layers, uint[] layerIndices,
                           AgesStreamCellDesc[] cells, AgesStreamProxyDesc[] proxies, uint flags)
        {
            var bytes = new List<byte> { (byte)'T', (byte)'E', (byte)'S', (byte)'T' };
            foreach (var c in cells) bytes.AddRange(BitConverter.GetBytes(c.key));
            foreach (var p in proxies) bytes.AddRange(BitConverter.GetBytes(p.source_cell));
            return bytes.ToArray();
        }
    }
}
