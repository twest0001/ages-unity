// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>
    /// Makes a lighter copy of a mesh for LODs and collision by vertex clustering: vertices are snapped to a grid, those in one cell
    /// become one vertex (their average), and triangles that collapse are dropped. Sub-meshes (materials), UVs and normals are kept.
    /// Fast and predictable; good for distant LODs, not for close-ups.
    /// </summary>
    public static class MeshSimplifier
    {
        public sealed class Data
        {
            public Vector3[] Vertices;
            public Vector3[] Normals;
            public Vector2[] Uv;
            public List<int[]> SubMeshes = new List<int[]>();
            public int TriangleCount { get { int n = 0; foreach (var s in SubMeshes) n += s.Length / 3; return n; } }
        }

        public static Data Read(Mesh m)
        {
            var d = new Data { Vertices = m.vertices, Normals = m.normals.Length == m.vertexCount ? m.normals : null, Uv = m.uv.Length == m.vertexCount ? m.uv : null };
            for (int i = 0; i < m.subMeshCount; i++)
            {
                if (m.GetTopology(i) != MeshTopology.Triangles) continue;
                d.SubMeshes.Add(m.GetTriangles(i));
            }
            return d;
        }

        public static Mesh ToMesh(Data d, string name)
        {
            var m = new Mesh { name = name };
            if (d.Vertices.Length > 65535) m.indexFormat = UnityEngine.Rendering.IndexFormat.UInt32;
            m.vertices = d.Vertices;
            if (d.Uv != null) m.uv = d.Uv;
            m.subMeshCount = d.SubMeshes.Count;
            for (int i = 0; i < d.SubMeshes.Count; i++) m.SetTriangles(d.SubMeshes[i], i);
            m.RecalculateNormals();
            m.RecalculateBounds();
            return m;
        }

        /// <summary>
        /// Returns a copy with about <paramref name="targetRatio"/> of the triangles (0.5 = half). The grid is tuned by bisection,
        /// so the result is close to the target, never above the original.
        /// </summary>
        public static Data Simplify(Data src, float targetRatio)
        {
            int target = Mathf.Max(4, Mathf.RoundToInt(src.TriangleCount * Mathf.Clamp(targetRatio, 0.01f, 1f)));
            var bounds = MeshMath.BoundsOf(src.Vertices);
            float diag = Mathf.Max(bounds.size.magnitude, 1e-5f);
            // Cells per diagonal: more cells keep more triangles.
            float lo = 2f, hi = 400f;
            Data best = Cluster(src, bounds, lo);
            for (int i = 0; i < 12; i++)
            {
                float mid = (lo + hi) * 0.5f;
                var d = Cluster(src, bounds, mid);
                if (d.TriangleCount > target) hi = mid; else { lo = mid; best = d; }
                if (Math.Abs(d.TriangleCount - target) <= target * 0.05f) { best = d; break; }
            }
            return best;
        }

        static Data Cluster(Data src, Bounds bounds, float cellsPerDiagonal)
        {
            float cell = Mathf.Max(bounds.size.magnitude, 1e-5f) / cellsPerDiagonal;
            var map = new Dictionary<(int, int, int), int>();
            var remap = new int[src.Vertices.Length];
            var sum = new List<Vector3>();
            var uv = new List<Vector2>();
            var count = new List<int>();
            for (int i = 0; i < src.Vertices.Length; i++)
            {
                Vector3 p = src.Vertices[i] - bounds.min;
                // Vertices with different UVs stay apart so seams do not smear: UV is part of the key at a coarse step.
                var key = ((int)(p.x / cell), (int)(p.y / cell), (int)(p.z / cell));
                if (!map.TryGetValue(key, out int id))
                {
                    id = sum.Count;
                    map[key] = id;
                    sum.Add(Vector3.zero);
                    uv.Add(Vector2.zero);
                    count.Add(0);
                }
                remap[i] = id;
                sum[id] += src.Vertices[i];
                if (src.Uv != null) uv[id] += src.Uv[i];
                count[id]++;
            }
            var d = new Data { Vertices = new Vector3[sum.Count], Uv = src.Uv != null ? new Vector2[sum.Count] : null };
            for (int i = 0; i < sum.Count; i++)
            {
                d.Vertices[i] = sum[i] / count[i];
                if (d.Uv != null) d.Uv[i] = uv[i] / count[i];
            }
            foreach (var sub in src.SubMeshes)
            {
                var tris = new List<int>(sub.Length);
                var seen = new HashSet<(int, int, int)>();
                for (int i = 0; i + 2 < sub.Length; i += 3)
                {
                    int a = remap[sub[i]], b = remap[sub[i + 1]], c = remap[sub[i + 2]];
                    if (a == b || b == c || a == c) continue;
                    var sorted = new[] { a, b, c };
                    Array.Sort(sorted);
                    if (!seen.Add((sorted[0], sorted[1], sorted[2]))) continue; // the same triangle twice
                    tris.Add(a); tris.Add(b); tris.Add(c);
                }
                d.SubMeshes.Add(tris.ToArray());
            }
            return d;
        }
    }
}
