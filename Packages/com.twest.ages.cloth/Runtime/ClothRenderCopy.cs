// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Cloth
{
    /// <summary>
    /// The 1.0 render path: the skinned renderer stops drawing the cloth submeshes (its bones
    /// keep animating) and a MeshRenderer in the same transform draws a dynamic copy whose
    /// positions, normals and tangents deform_range writes every frame.
    /// </summary>
    sealed class ClothRenderCopy : IDisposable
    {
        readonly SkinnedMeshRenderer _source;
        readonly bool _wasOff;
        readonly Mesh _originalMesh;
        Mesh _trimmed;
        GameObject _go;
        public readonly Mesh Mesh;
        public readonly MeshRenderer Renderer;
        public readonly int VertexCount;

        public ClothRenderCopy(SkinnedMeshRenderer source, ClothRenderData data)
        {
            _source = source;
            _wasOff = source.forceRenderingOff;
            _originalMesh = source.sharedMesh;
            VertexCount = data.VertexCount;

            Mesh = new Mesh { name = _originalMesh ? _originalMesh.name + " (AGES cloth)" : "AGES cloth", hideFlags = HideFlags.DontSave };
            Mesh.MarkDynamic();
            Build(data);

            _go = new GameObject("AGES cloth render") { hideFlags = HideFlags.HideAndDontSave, layer = source.gameObject.layer };
            _go.transform.SetParent(source.transform, false);
            _go.AddComponent<MeshFilter>().sharedMesh = Mesh;
            Renderer = _go.AddComponent<MeshRenderer>();
            var materials = source.sharedMaterials;
            var used = new Material[data.parts.Count];
            for (int i = 0; i < used.Length; i++)
                used[i] = materials.Length == 0 ? null : materials[Mathf.Min(data.parts[i].sourceSubmesh, materials.Length - 1)];
            Renderer.sharedMaterials = used;
            Renderer.shadowCastingMode = source.shadowCastingMode;
            Renderer.receiveShadows = source.receiveShadows;
            Renderer.lightProbeUsage = source.lightProbeUsage;
            Renderer.reflectionProbeUsage = source.reflectionProbeUsage;
            Renderer.renderingLayerMask = source.renderingLayerMask;

            if (!data.partial) source.forceRenderingOff = true;
            else if (_originalMesh)
            {
                _trimmed = Object.Instantiate(_originalMesh);
                _trimmed.hideFlags = HideFlags.DontSave;
                foreach (var part in data.parts)
                    if (part.sourceSubmesh < _trimmed.subMeshCount)
                        _trimmed.SetTriangles(Array.Empty<int>(), part.sourceSubmesh, false);
                source.sharedMesh = _trimmed;
            }
        }

        void Build(ClothRenderData data)
        {
            int n = data.VertexCount;
            bool colors = data.colors.Length == n, uv0 = data.uv0.Length == n, uv1 = data.uv1.Length == n;
            var layout = new System.Collections.Generic.List<VertexAttributeDescriptor>
            {
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4, 0),
            };
            int stride = 0;
            if (colors)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.UNorm8, 4, 1));
                stride += 4;
            }
            if (uv0)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 4, 1));
                stride += 16;
            }
            if (uv1)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.TexCoord1, VertexAttributeFormat.Float32, 4, 1));
                stride += 16;
            }
            Mesh.SetVertexBufferParams(n, layout.ToArray());

            using (var stream0 = new NativeArray<ClothVertex>(n, Allocator.Temp))
            {
                var s0 = stream0;
                for (int i = 0; i < n; i++) s0[i] = Rest(data, i);
                Mesh.SetVertexBufferData(s0, 0, 0, n, 0);
            }
            if (stride > 0)
            {
                using (var stream1 = new NativeArray<byte>(n * stride, Allocator.Temp))
                {
                    unsafe
                    {
                        byte* p = (byte*)stream1.GetUnsafePtr();
                        for (int i = 0; i < n; i++)
                        {
                            if (colors) { *(Color32*)p = data.colors[i]; p += 4; }
                            if (uv0) { *(Vector4*)p = data.uv0[i]; p += 16; }
                            if (uv1) { *(Vector4*)p = data.uv1[i]; p += 16; }
                        }
                    }
                    Mesh.SetVertexBufferData(stream1, 0, 0, stream1.Length, 1);
                }
            }

            Mesh.indexFormat = n > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16;
            Mesh.subMeshCount = data.parts.Count;
            for (int i = 0; i < data.parts.Count; i++) Mesh.SetTriangles(data.parts[i].indices, i, false);
            var bounds = new Bounds(n > 0 ? data.positions[0] : Vector3.zero, Vector3.zero);
            foreach (var p in data.positions) bounds.Encapsulate(p);
            Mesh.bounds = bounds;
        }

        public static ClothVertex Rest(ClothRenderData data, int i) => new ClothVertex
        {
            position = data.positions[i],
            normal = i < data.normals.Length ? data.normals[i] : Vector3.up,
            tangent = data.tangents.Length > i ? data.tangents[i] : new Vector4(1, 0, 0, 1),
        };

        public void Upload(NativeArray<ClothVertex> vertices, int offset)
        {
            Mesh.SetVertexBufferData(vertices, offset, 0, VertexCount, 0,
                MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices);
        }

        // Torn-triangle hiding: render triangle -> nearest sim triangle at rest, per LOD.
        int[] _renderToSim;
        int _mappedLod = -1;
        bool _hidden;
        readonly System.Collections.Generic.HashSet<long> _tornEdges = new System.Collections.Generic.HashSet<long>();
        readonly System.Collections.Generic.List<int> _kept = new System.Collections.Generic.List<int>();

        static long EdgeKey(int a, int b) => a < b ? ((long)a << 32) | (uint)b : ((long)b << 32) | (uint)a;

        /// <summary>
        /// Stops drawing the render triangles that sit on torn simulation triangles: a sim
        /// triangle is torn when any of its edges is in <paramref name="tears"/> (the native
        /// rule). Rebuilds the index buffers; runs only when new tears arrive.
        /// </summary>
        public void HideTorn(ClothRenderData data, ClothSimLod lod, int lodIndex, System.Collections.Generic.IReadOnlyList<ClothTear> tears)
        {
            if (data == null || lod == null || lod.TriangleCount == 0) return;
            if (_mappedLod != lodIndex || _renderToSim == null) Map(data, lod, lodIndex);
            _tornEdges.Clear();
            for (int i = 0; i < tears.Count; i++) _tornEdges.Add(EdgeKey(tears[i].a, tears[i].b));
            if (_tornEdges.Count == 0) { ShowAllTriangles(data); return; }

            var tris = lod.triangles;
            int simCount = lod.TriangleCount;
            var torn = new bool[simCount];
            for (int t = 0; t < simCount; t++)
            {
                int a = tris[t * 3], b = tris[t * 3 + 1], c = tris[t * 3 + 2];
                torn[t] = _tornEdges.Contains(EdgeKey(a, b)) || _tornEdges.Contains(EdgeKey(b, c)) || _tornEdges.Contains(EdgeKey(c, a));
            }
            int renderTri = 0;
            for (int part = 0; part < data.parts.Count; part++)
            {
                var idx = data.parts[part].indices;
                _kept.Clear();
                for (int i = 0; i + 2 < idx.Length; i += 3, renderTri++)
                {
                    int sim = _renderToSim[renderTri];
                    if (sim >= 0 && torn[sim]) continue;
                    _kept.Add(idx[i]); _kept.Add(idx[i + 1]); _kept.Add(idx[i + 2]);
                }
                Mesh.SetTriangles(_kept, part, false);
            }
            _hidden = true;
        }

        /// <summary>Draws every render triangle again (after a repair or a LOD change).</summary>
        public void ShowAllTriangles(ClothRenderData data)
        {
            if (!_hidden || data == null) return;
            for (int i = 0; i < data.parts.Count && i < Mesh.subMeshCount; i++) Mesh.SetTriangles(data.parts[i].indices, i, false);
            _hidden = false;
        }

        /// <summary>Number of render triangles hidden as torn (tests and debug).</summary>
        public int HiddenTriangleCount
        {
            get
            {
                if (!_hidden) return 0;
                int total = 0;
                for (int i = 0; i < Mesh.subMeshCount; i++) total += (int)Mesh.GetIndexCount(i);
                int all = 0;
                foreach (var p in _partsCache) all += p;
                return (all - total) / 3;
            }
        }
        int[] _partsCache = Array.Empty<int>();

        // Nearest sim triangle (closest point) to each render triangle's centroid, both at rest.
        void Map(ClothRenderData data, ClothSimLod lod, int lodIndex)
        {
            var sp = lod.positions;
            var st = lod.triangles;
            int simCount = lod.TriangleCount;
            var centers = new Vector3[simCount];
            float cell = 0;
            for (int t = 0; t < simCount; t++)
            {
                Vector3 a = sp[st[t * 3]], b = sp[st[t * 3 + 1]], c = sp[st[t * 3 + 2]];
                centers[t] = (a + b + c) / 3f;
                cell = Mathf.Max(cell, (a - b).magnitude, (b - c).magnitude, (c - a).magnitude);
            }
            cell = Mathf.Max(cell, 1e-4f);
            var grid = new System.Collections.Generic.Dictionary<Vector3Int, System.Collections.Generic.List<int>>();
            for (int t = 0; t < simCount; t++)
            {
                var k = Cell(centers[t], cell);
                if (!grid.TryGetValue(k, out var list)) grid[k] = list = new System.Collections.Generic.List<int>(4);
                list.Add(t);
            }

            int renderTris = 0;
            foreach (var part in data.parts) renderTris += part.indices.Length / 3;
            _renderToSim = new int[renderTris];
            _partsCache = new int[data.parts.Count];
            int r = 0;
            var rp = data.positions;
            for (int part = 0; part < data.parts.Count; part++)
            {
                var idx = data.parts[part].indices;
                _partsCache[part] = idx.Length - idx.Length % 3;
                for (int i = 0; i + 2 < idx.Length; i += 3, r++)
                {
                    var q = (rp[idx[i]] + rp[idx[i + 1]] + rp[idx[i + 2]]) / 3f;
                    var k = Cell(q, cell);
                    int best = -1;
                    float bestD = float.MaxValue;
                    for (int dx = -1; dx <= 1; dx++)
                    for (int dy = -1; dy <= 1; dy++)
                    for (int dz = -1; dz <= 1; dz++)
                    {
                        if (!grid.TryGetValue(new Vector3Int(k.x + dx, k.y + dy, k.z + dz), out var list)) continue;
                        foreach (int t in list)
                        {
                            float d = (ClosestOnTriangle(q, sp[st[t * 3]], sp[st[t * 3 + 1]], sp[st[t * 3 + 2]]) - q).sqrMagnitude;
                            if (d < bestD) { bestD = d; best = t; }
                        }
                    }
                    if (best < 0)   // far from every sim triangle centre: brute force
                        for (int t = 0; t < simCount; t++)
                        {
                            float d = (centers[t] - q).sqrMagnitude;
                            if (d < bestD) { bestD = d; best = t; }
                        }
                    _renderToSim[r] = best;
                }
            }
            _mappedLod = lodIndex;
        }

        static Vector3Int Cell(Vector3 p, float size) =>
            new Vector3Int(Mathf.FloorToInt(p.x / size), Mathf.FloorToInt(p.y / size), Mathf.FloorToInt(p.z / size));

        static Vector3 ClosestOnTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c)
        {
            Vector3 ab = b - a, ac = c - a, ap = p - a;
            float d1 = Vector3.Dot(ab, ap), d2 = Vector3.Dot(ac, ap);
            if (d1 <= 0 && d2 <= 0) return a;
            Vector3 bp = p - b;
            float d3 = Vector3.Dot(ab, bp), d4 = Vector3.Dot(ac, bp);
            if (d3 >= 0 && d4 <= d3) return b;
            float vc = d1 * d4 - d3 * d2;
            if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
            Vector3 cp = p - c;
            float d5 = Vector3.Dot(ab, cp), d6 = Vector3.Dot(ac, cp);
            if (d6 >= 0 && d5 <= d6) return c;
            float vb = d5 * d2 - d1 * d6;
            if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
            float va = d3 * d6 - d5 * d4;
            if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            float denom = 1f / (va + vb + vc);
            return a + ab * (vb * denom) + ac * (vc * denom);
        }

        public void Dispose()
        {
            if (_source)
            {
                _source.forceRenderingOff = _wasOff;
                if (_trimmed && _source.sharedMesh == _trimmed) _source.sharedMesh = _originalMesh;
            }
            Destroy(_go);
            Destroy(Mesh);
            Destroy(_trimmed);
            _go = null;
            _trimmed = null;
        }

        static void Destroy(Object o)
        {
            if (!o) return;
            if (Application.isPlaying) Object.Destroy(o);
            else Object.DestroyImmediate(o);
        }
    }
}
