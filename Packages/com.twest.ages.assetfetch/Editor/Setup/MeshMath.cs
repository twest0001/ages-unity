// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Geometry helpers on plain arrays (no Unity Mesh), so they are easy to test.</summary>
    public static class MeshMath
    {
        public static Bounds BoundsOf(IReadOnlyList<Vector3> v)
        {
            if (v.Count == 0) return new Bounds();
            var b = new Bounds(v[0], Vector3.zero);
            for (int i = 1; i < v.Count; i++) b.Encapsulate(v[i]);
            return b;
        }

        /// <summary>Volume enclosed by a closed triangle mesh (divergence theorem), always positive.</summary>
        public static double Volume(IReadOnlyList<Vector3> v, IReadOnlyList<int> tris)
        {
            double sum = 0;
            for (int i = 0; i + 2 < tris.Count; i += 3)
            {
                Vector3 a = v[tris[i]], b = v[tris[i + 1]], c = v[tris[i + 2]];
                sum += Vector3.Dot(a, Vector3.Cross(b, c)) / 6.0;
            }
            return Math.Abs(sum);
        }

        /// <summary>True when every edge is shared by exactly two triangles (vertices at the same place count as one).</summary>
        public static bool IsClosed(IReadOnlyList<Vector3> v, IReadOnlyList<int> tris, float weld = 1e-5f)
        {
            if (tris.Count == 0) return false;
            var id = new Dictionary<(long, long, long), int>();
            int Weld(Vector3 p)
            {
                var key = ((long)Math.Round(p.x / weld), (long)Math.Round(p.y / weld), (long)Math.Round(p.z / weld));
                if (!id.TryGetValue(key, out int n)) id[key] = n = id.Count;
                return n;
            }
            var edges = new Dictionary<(int, int), int>();
            for (int i = 0; i + 2 < tris.Count; i += 3)
            {
                int a = Weld(v[tris[i]]), b = Weld(v[tris[i + 1]]), c = Weld(v[tris[i + 2]]);
                if (a == b || b == c || a == c) continue; // degenerate
                foreach (var (p, q) in new[] { (a, b), (b, c), (c, a) })
                {
                    var key = p < q ? (p, q) : (q, p);
                    edges.TryGetValue(key, out int n);
                    edges[key] = n + 1;
                }
            }
            foreach (int n in edges.Values) if (n != 2) return false;
            return edges.Count > 0;
        }

        /// <summary>
        /// Marks the voxels of an n×n×n grid over <paramref name="bounds"/> that hold solid matter: the surface
        /// is sampled into voxels, then every empty voxel the outside can reach is cleared (what remains is inside or surface).
        /// Index is x + n*(y + n*z).
        /// </summary>
        public static bool[] Voxelize(IReadOnlyList<Vector3> v, IReadOnlyList<int> tris, Bounds bounds, int n)
        {
            var surface = new bool[n * n * n];
            Vector3 min = bounds.min, size = Vector3.Max(bounds.size, new Vector3(1e-4f, 1e-4f, 1e-4f));
            Vector3 cell = new Vector3(size.x / n, size.y / n, size.z / n);

            void Mark(Vector3 p)
            {
                int x = Mathf.Clamp((int)((p.x - min.x) / cell.x), 0, n - 1);
                int y = Mathf.Clamp((int)((p.y - min.y) / cell.y), 0, n - 1);
                int z = Mathf.Clamp((int)((p.z - min.z) / cell.z), 0, n - 1);
                surface[x + n * (y + n * z)] = true;
            }

            float step = Mathf.Min(cell.x, Mathf.Min(cell.y, cell.z)) * 0.5f;
            for (int i = 0; i + 2 < tris.Count; i += 3)
            {
                Vector3 a = v[tris[i]], b = v[tris[i + 1]], c = v[tris[i + 2]];
                float longest = Mathf.Max((b - a).magnitude, Mathf.Max((c - b).magnitude, (a - c).magnitude));
                int k = Mathf.Clamp(Mathf.CeilToInt(longest / step), 1, 96);
                for (int s = 0; s <= k; s++)
                    for (int t = 0; t <= k - s; t++)
                        Mark(a + (b - a) * (s / (float)k) + (c - a) * (t / (float)k));
            }

            // Flood the outside from the border through empty voxels.
            var outside = new bool[surface.Length];
            var stack = new Stack<int>();
            void Push(int x, int y, int z)
            {
                int i = x + n * (y + n * z);
                if (!surface[i] && !outside[i]) { outside[i] = true; stack.Push(i); }
            }
            for (int a = 0; a < n; a++)
                for (int b = 0; b < n; b++)
                {
                    Push(a, b, 0); Push(a, b, n - 1); Push(a, 0, b); Push(a, n - 1, b); Push(0, a, b); Push(n - 1, a, b);
                }
            while (stack.Count > 0)
            {
                int i = stack.Pop();
                int x = i % n, y = i / n % n, z = i / (n * n);
                if (x > 0) Push(x - 1, y, z);
                if (x < n - 1) Push(x + 1, y, z);
                if (y > 0) Push(x, y - 1, z);
                if (y < n - 1) Push(x, y + 1, z);
                if (z > 0) Push(x, y, z - 1);
                if (z < n - 1) Push(x, y, z + 1);
            }
            var solid = new bool[surface.Length];
            for (int i = 0; i < solid.Length; i++) solid[i] = !outside[i];
            return solid;
        }

        /// <summary>Covers the solid voxels with boxes, growing each in x, then y, then z as far as it stays solid.</summary>
        public static List<(Vector3Int min, Vector3Int max)> GreedyBoxes(bool[] solid, int n)
        {
            var used = new bool[solid.Length];
            var boxes = new List<(Vector3Int, Vector3Int)>();
            bool Free(int x, int y, int z) { int i = x + n * (y + n * z); return solid[i] && !used[i]; }
            for (int z = 0; z < n; z++)
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++)
                    {
                        if (!Free(x, y, z)) continue;
                        int x1 = x;
                        while (x1 + 1 < n && Free(x1 + 1, y, z)) x1++;
                        int y1 = y;
                        while (y1 + 1 < n && RowFree(x, x1, y1 + 1, z)) y1++;
                        int z1 = z;
                        while (z1 + 1 < n && PlaneFree(x, x1, y, y1, z1 + 1)) z1++;
                        for (int zz = z; zz <= z1; zz++)
                            for (int yy = y; yy <= y1; yy++)
                                for (int xx = x; xx <= x1; xx++) used[xx + n * (yy + n * zz)] = true;
                        boxes.Add((new Vector3Int(x, y, z), new Vector3Int(x1, y1, z1)));
                    }
            return boxes;

            bool RowFree(int xa, int xb, int yy, int zz) { for (int i = xa; i <= xb; i++) if (!Free(i, yy, zz)) return false; return true; }
            bool PlaneFree(int xa, int xb, int ya, int yb, int zz) { for (int j = ya; j <= yb; j++) if (!RowFree(xa, xb, j, zz)) return false; return true; }
        }

        /// <summary>
        /// Splits a mesh into at most <paramref name="maxBoxes"/> boxes (in the mesh's own space). The grid starts at
        /// <paramref name="resolution"/> and gets coarser until the box count fits.
        /// </summary>
        public static List<Bounds> DecomposeToBoxes(IReadOnlyList<Vector3> v, IReadOnlyList<int> tris, int maxBoxes, int resolution = 24)
        {
            var b = BoundsOf(v);
            for (int n = resolution; n >= 3; n = n > 12 ? n - 4 : n - 1)
            {
                var solid = Voxelize(v, tris, b, n);
                var boxes = GreedyBoxes(solid, n);
                if (boxes.Count <= maxBoxes || n == 3)
                {
                    var cell = new Vector3(b.size.x / n, b.size.y / n, b.size.z / n);
                    var list = new List<Bounds>();
                    foreach (var (mn, mx) in boxes)
                    {
                        Vector3 lo = b.min + Vector3.Scale(cell, (Vector3)mn), hi = b.min + Vector3.Scale(cell, (Vector3)(mx + Vector3Int.one));
                        var box = new Bounds();
                        box.SetMinMax(lo, hi);
                        list.Add(box);
                    }
                    // A tiny mesh may give no voxels: fall back to the box around the mesh.
                    if (list.Count == 0) list.Add(b);
                    // Still too many at the coarsest grid: merge the smallest into one box around them.
                    while (list.Count > maxBoxes)
                    {
                        list.Sort((p, q) => (q.size.x * q.size.y * q.size.z).CompareTo(p.size.x * p.size.y * p.size.z));
                        var merged = list[list.Count - 2];
                        merged.Encapsulate(list[list.Count - 1]);
                        list.RemoveRange(list.Count - 2, 2);
                        list.Add(merged);
                    }
                    return list;
                }
            }
            return new List<Bounds> { b };
        }
    }
}
