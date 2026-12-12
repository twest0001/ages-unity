// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Water
{
    /// <summary>
    /// The grids drawn for each tile density: a square of (cells + 1)^2 vertices with x and z in 0..1.
    /// Density 0 is the finest; each next one has half the cells down to a floor of 4.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // cache of plain meshes, rebuilt when destroyed
    public static class WaterTileMeshes
    {
        public const int FinestCells = 64;
        static readonly Dictionary<int, Mesh> s_Meshes = new Dictionary<int, Mesh>();

        public static int CellsFor(int density)
        {
            int cells = FinestCells >> Mathf.Max(density, 0);
            return Mathf.Max(cells, 4);
        }

        public static Mesh Get(int density)
        {
            int cells = CellsFor(density);
            if (s_Meshes.TryGetValue(cells, out var mesh) && mesh != null) return mesh;
            mesh = Build(cells);
            s_Meshes[cells] = mesh;
            return mesh;
        }

        public static Mesh Build(int cells)
        {
            int side = cells + 1;
            var vertices = new Vector3[side * side];
            for (int z = 0; z < side; ++z)
                for (int x = 0; x < side; ++x)
                    vertices[z * side + x] = new Vector3((float)x / cells, 0f, (float)z / cells);
            var indices = new ushort[cells * cells * 6];
            int at = 0;
            for (int z = 0; z < cells; ++z)
                for (int x = 0; x < cells; ++x)
                {
                    int i = z * side + x;
                    // Alternate the diagonal so the grid has no preferred direction.
                    bool flip = ((x + z) & 1) != 0;
                    ushort a = (ushort)i, b = (ushort)(i + 1), c = (ushort)(i + side), d = (ushort)(i + side + 1);
                    if (flip) { indices[at++] = a; indices[at++] = c; indices[at++] = b; indices[at++] = b; indices[at++] = c; indices[at++] = d; }
                    else { indices[at++] = a; indices[at++] = c; indices[at++] = d; indices[at++] = a; indices[at++] = d; indices[at++] = b; }
                }
            var mesh = new Mesh { name = $"AGES Water Tile {cells}", hideFlags = HideFlags.HideAndDontSave };
            mesh.indexFormat = IndexFormat.UInt16;
            mesh.vertices = vertices;
            mesh.SetIndices(indices, MeshTopology.Triangles, 0);
            mesh.bounds = new Bounds(new Vector3(0.5f, 0f, 0.5f), new Vector3(1f, 1f, 1f));
            mesh.UploadMeshData(true);
            return mesh;
        }
    }
}
