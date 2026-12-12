// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Cloth.EditorTools
{
    /// <summary>
    /// Builds a coarse simulation mesh from a fine render mesh (vertex clustering on a grid, keeping the two faces of a
    /// sheet apart and the outline in place). The cloth asset binds every render vertex to this proxy, so the simulation
    /// costs a few hundred to a couple of thousand vertices however finely the mesh is modelled.
    /// </summary>
    public static class ClothDecimator
    {
        /// <summary>Spacing, in meters, that one simulation vertex covers on average when the budget is automatic.</summary>
        public const float AutoSpacing = 0.12f;
        public const int DefaultMaxVertices = 1000;
        public const int MinVertices = 150;

        /// <summary>Welded vertex count and surface area (square meters in mesh space) of the chosen submeshes.</summary>
        public static void Measure(Mesh mesh, int[] submeshes, float weld, out int vertices, out float area)
        {
            Gather(mesh, submeshes, weld, out var positions, out var tris, out _);
            vertices = positions.Count;
            area = 0f;
            for (int i = 0; i + 2 < tris.Count; i += 3)
                area += Vector3.Cross(positions[tris[i + 1]] - positions[tris[i]], positions[tris[i + 2]] - positions[tris[i]]).magnitude * 0.5f;
        }

        /// <summary>The vertex budget of one piece: about one vertex per <see cref="AutoSpacing"/> of surface, at most <paramref name="maxVertices"/>.</summary>
        public static int Budget(float area, int maxVertices)
        {
            maxVertices = Mathf.Max(MinVertices, maxVertices);
            return Mathf.Clamp(Mathf.RoundToInt(area / (AutoSpacing * AutoSpacing)), MinVertices, maxVertices);
        }

        static void Gather(Mesh mesh, int[] submeshes, float weld, out List<Vector3> welded, out List<int> triangles, out int[] remap)
        {
            var vertices = mesh.vertices;
            remap = null;
            welded = ClothBuilder.Weld(vertices, Mathf.Max(1e-6f, weld), out remap);
            triangles = new List<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                if (submeshes != null && submeshes.Length > 0 && Array.IndexOf(submeshes, s) < 0) continue;
                var idx = mesh.GetTriangles(s);
                for (int i = 0; i + 2 < idx.Length; i += 3)
                {
                    int a = remap[idx[i]], b = remap[idx[i + 1]], c = remap[idx[i + 2]];
                    if (a == b || b == c || a == c) continue;
                    triangles.Add(a); triangles.Add(b); triangles.Add(c);
                }
            }
        }

        /// <summary>
        /// A coarser mesh with at most about <paramref name="target"/> vertices, in the space of <paramref name="mesh"/>,
        /// or null when the mesh already has no more than that (or no usable triangles).
        /// </summary>
        public static Mesh Decimate(Mesh mesh, int[] submeshes, int target, float weld)
        {
            Gather(mesh, submeshes, weld, out var pos, out var tris, out _);
            int n = pos.Count;
            if (n <= target || tris.Count < 3) return null;

            // Normals (area weighted) and open edges.
            var normals = new Vector3[n];
            var edges = new Dictionary<long, int>();
            for (int i = 0; i + 2 < tris.Count; i += 3)
            {
                int a = tris[i], b = tris[i + 1], c = tris[i + 2];
                var nrm = Vector3.Cross(pos[b] - pos[a], pos[c] - pos[a]);
                normals[a] += nrm; normals[b] += nrm; normals[c] += nrm;
                Count(edges, a, b); Count(edges, b, c); Count(edges, c, a);
            }
            var boundary = new bool[n];
            foreach (var kv in edges)
                if (kv.Value == 1) { boundary[(int)(kv.Key >> 32)] = true; boundary[(int)(kv.Key & 0xffffffff)] = true; }
            var side = new int[n];
            for (int i = 0; i < n; i++) side[i] = Side(normals[i]);

            var min = pos[0]; var max = pos[0];
            foreach (var p in pos) { min = Vector3.Min(min, p); max = Vector3.Max(max, p); }
            float lo = (max - min).magnitude / 4096f, hi = (max - min).magnitude;
            var keys = new Dictionary<(int, int, int, int), int>();
            var cluster = new int[n];
            int Run(float cell)
            {
                keys.Clear();
                for (int i = 0; i < n; i++)
                {
                    var p = pos[i] - min;
                    var key = (Mathf.FloorToInt(p.x / cell), Mathf.FloorToInt(p.y / cell), Mathf.FloorToInt(p.z / cell), side[i]);
                    if (!keys.TryGetValue(key, out int id)) keys[key] = id = keys.Count;
                    cluster[i] = id;
                }
                return keys.Count;
            }
            for (int it = 0; it < 28; it++)
            {
                float mid = (lo + hi) * 0.5f;
                if (Run(mid) > target) lo = mid; else hi = mid;
            }
            int count = Run(hi);
            if (count < 4) return null;

            // One vertex per cluster: the mean of its outline vertices if it has any, else of all of them.
            var sum = new Vector3[count]; var weight = new int[count]; var hasEdge = new bool[count];
            for (int pass = 0; pass < 2; pass++)
                for (int i = 0; i < n; i++)
                {
                    int c = cluster[i];
                    if (pass == 0) { if (boundary[i]) hasEdge[c] = true; continue; }
                    if (hasEdge[c] && !boundary[i]) continue;
                    sum[c] += pos[i]; weight[c]++;
                }
            var outPos = new Vector3[count];
            for (int c = 0; c < count; c++) outPos[c] = sum[c] / Mathf.Max(1, weight[c]);
            // An outline vertex stays ON the outline: the mean of a bend in the border would cut the corner and shrink
            // hems and rims, so the border vertex nearest to the mean takes its place.
            var best = new float[count];
            for (int c = 0; c < count; c++) best[c] = float.MaxValue;
            var keep = new Vector3[count];
            for (int i = 0; i < n; i++)
            {
                int c = cluster[i];
                if (!hasEdge[c] || !boundary[i]) continue;
                float d = (pos[i] - outPos[c]).sqrMagnitude;
                if (d < best[c]) { best[c] = d; keep[c] = pos[i]; }
            }
            for (int c = 0; c < count; c++)
                if (hasEdge[c] && best[c] < float.MaxValue) outPos[c] = keep[c];

            var seen = new HashSet<(int, int, int)>();
            var outTris = new List<int>();
            for (int i = 0; i + 2 < tris.Count; i += 3)
            {
                int a = cluster[tris[i]], b = cluster[tris[i + 1]], c = cluster[tris[i + 2]];
                if (a == b || b == c || a == c) continue;
                if (!seen.Add(Sorted(a, b, c))) continue;
                outTris.Add(a); outTris.Add(b); outTris.Add(c);
            }
            if (outTris.Count < 3) return null;

            // Drop vertices no triangle uses.
            var used = new int[count];
            for (int i = 0; i < used.Length; i++) used[i] = -1;
            var finalPos = new List<Vector3>();
            for (int i = 0; i < outTris.Count; i++)
            {
                int c = outTris[i];
                if (used[c] < 0) { used[c] = finalPos.Count; finalPos.Add(outPos[c]); }
                outTris[i] = used[c];
            }
            var result = new Mesh { name = mesh.name + " (cloth sim)", hideFlags = HideFlags.HideAndDontSave };
            if (finalPos.Count > 65535) result.indexFormat = IndexFormat.UInt32;
            result.SetVertices(finalPos);
            result.SetTriangles(outTris, 0);
            result.RecalculateNormals();
            return result;
        }

        static void Count(Dictionary<long, int> edges, int a, int b)
        {
            long key = a < b ? ((long)a << 32) | (uint)b : ((long)b << 32) | (uint)a;
            edges.TryGetValue(key, out int c);
            edges[key] = c + 1;
        }

        static (int, int, int) Sorted(int a, int b, int c)
        {
            if (a > b) (a, b) = (b, a);
            if (b > c) (b, c) = (c, b);
            if (a > b) (a, b) = (b, a);
            return (a, b, c);
        }

        // The dominant axis of a normal and its sign: keeps the two faces of a sheet in different clusters.
        static int Side(Vector3 n)
        {
            float ax = Mathf.Abs(n.x), ay = Mathf.Abs(n.y), az = Mathf.Abs(n.z);
            if (ax >= ay && ax >= az) return n.x >= 0 ? 0 : 1;
            if (ay >= az) return n.y >= 0 ? 2 : 3;
            return n.z >= 0 ? 4 : 5;
        }
    }
}
