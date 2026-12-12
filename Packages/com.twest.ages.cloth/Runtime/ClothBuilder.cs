// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>How a new asset's max distance map is filled (which vertices stay with the skeleton).</summary>
    public enum ClothPinMode
    {
        /// <summary>The top band of the mesh is pinned; max distance grows below it.</summary>
        TopBand,
        /// <summary>A vertex colour channel scales the max distance (0 = pinned).</summary>
        VertexColor,
        /// <summary>The same max distance everywhere (nothing pinned unless it is 0).</summary>
        Uniform,
        /// <summary>No max distance map: every vertex is free (flags tied only by a later paint).</summary>
        None,
    }

    [Serializable]
    public struct ClothBuildOptions
    {
        /// <summary>Submeshes that become cloth; null or empty = all.</summary>
        [Tooltip("Submeshes that become cloth; null or empty = all.")]
        public int[] submeshes;
        /// <summary>Sim vertices closer than this are one (component units).</summary>
        [Tooltip("Sim vertices closer than this are one (component units).")]
        public float weldTolerance;
        /// <summary>Optional low-poly simulation mesh in the same space as the skinned mesh.</summary>
        [Tooltip("Optional low-poly simulation mesh in the same space as the skinned mesh.")]
        public Mesh simMesh;
        /// <summary>Optional further sim LODs, coarsest last.</summary>
        [Tooltip("Optional further sim LODs, coarsest last.")]
        public Mesh[] extraLods;
        [Tooltip("How the builder chooses which vertices are pinned to the animation.")]
        public ClothPinMode pin;
        /// <summary>TopBand: fraction of the mesh height that is pinned.</summary>
        [Tooltip("TopBand: fraction of the mesh height that is pinned.")]
        public float pinBand;
        /// <summary>Max distance of free vertices (component units).</summary>
        [Tooltip("Max distance of free vertices (component units).")]
        public float maxDistance;
        /// <summary>VertexColor: 0 = R, 1 = G, 2 = B, 3 = A.</summary>
        [Tooltip("VertexColor: 0 = R, 1 = G, 2 = B, 3 = A.")]
        public int colorChannel;

        public static ClothBuildOptions Default => new ClothBuildOptions
        {
            weldTolerance = 0.0005f, pin = ClothPinMode.TopBand, pinBand = 0.06f, maxDistance = 1f,
        };
    }

    /// <summary>Fills an AgesClothAsset from a SkinnedMeshRenderer. Call Cook() on the result.</summary>
    public static class ClothBuilder
    {
        struct Skin
        {
            public byte[] counts;
            public ushort[] bones;
            public float[] weights;
            public int[] starts;
        }

        public static void Build(AgesClothAsset asset, SkinnedMeshRenderer smr, ClothBuildOptions options)
        {
            if (!smr || !smr.sharedMesh) throw new ArgumentException("pick a SkinnedMeshRenderer with a mesh");
            var mesh = smr.sharedMesh;
            var bones = smr.bones;
            var bindposes = mesh.bindposes;
            if (bones.Length == 0 || bindposes.Length == 0)
            {
                bones = new[] { smr.transform };
                bindposes = new[] { Matrix4x4.identity };
            }
            if (bones.Length > AgesClothH.AGES_CLOTH_MAX_BONES) throw new ArgumentException("the skeleton has too many bones");

            var submeshes = new List<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
                if (options.submeshes == null || options.submeshes.Length == 0 || Array.IndexOf(options.submeshes, s) >= 0)
                    submeshes.Add(s);
            if (submeshes.Count == 0) throw new ArgumentException("no submesh selected");

            // Mesh space -> component space at the reference pose, from the root bone's current pose.
            int reference = Math.Max(0, Array.IndexOf(bones, smr.rootBone));
            if (!bones[reference]) reference = Array.FindIndex(bones, b => b);
            if (reference < 0) throw new ArgumentException("the renderer has no bones");
            var toComponent = smr.transform.worldToLocalMatrix * bones[reference].localToWorldMatrix * bindposes[reference];
            bool mirrored = toComponent.determinant < 0;
            var normalMatrix = toComponent.inverse.transpose;

            asset.sourceMesh = mesh;
            asset.boneNames = new string[bones.Length];
            asset.bindPoses = new Matrix4x4[bones.Length];
            for (int i = 0; i < bones.Length; i++)
            {
                asset.boneNames[i] = bones[i] ? bones[i].name : "bone" + i;
                asset.bindPoses[i] = toComponent * bindposes[i].inverse;
            }
            asset.referenceBone = reference;

            var render = new ClothRenderData { partial = submeshes.Count < mesh.subMeshCount };
            var vertices = mesh.vertices;
            var normals = mesh.normals;
            var tangents = mesh.tangents;
            var colors = mesh.colors32;
            var uv0 = new List<Vector4>();
            var uv1 = new List<Vector4>();
            mesh.GetUVs(0, uv0);
            mesh.GetUVs(1, uv1);
            var skin = ReadSkin(mesh, bones.Length);

            var remap = new int[vertices.Length];
            for (int i = 0; i < remap.Length; i++) remap[i] = -1;
            var map = new List<int>();
            foreach (int s in submeshes)
            {
                var indices = mesh.GetTriangles(s);
                for (int i = 0; i < indices.Length; i++)
                {
                    int v = indices[i];
                    if (remap[v] < 0)
                    {
                        remap[v] = map.Count;
                        map.Add(v);
                    }
                    indices[i] = remap[v];
                }
                if (mirrored) Flip(indices);
                render.parts.Add(new ClothRenderData.Part { sourceSubmesh = s, indices = indices });
            }

            int n = map.Count;
            if (n > AgesClothH.AGES_CLOTH_MAX_RENDER_VERTICES) throw new ArgumentException("the mesh has too many vertices");
            render.vertexMap = map.ToArray();
            render.positions = new Vector3[n];
            render.normals = new Vector3[n];
            render.tangents = tangents.Length == vertices.Length ? new Vector4[n] : Array.Empty<Vector4>();
            render.uv0 = uv0.Count == vertices.Length ? new Vector4[n] : Array.Empty<Vector4>();
            render.uv1 = uv1.Count == vertices.Length ? new Vector4[n] : Array.Empty<Vector4>();
            render.colors = colors.Length == vertices.Length ? new Color32[n] : Array.Empty<Color32>();
            for (int i = 0; i < n; i++)
            {
                int v = map[i];
                render.positions[i] = toComponent.MultiplyPoint3x4(vertices[v]);
                if (normals.Length == vertices.Length) render.normals[i] = normalMatrix.MultiplyVector(normals[v]).normalized;
                if (render.tangents.Length > 0)
                {
                    var t = tangents[v];
                    Vector3 d = toComponent.MultiplyVector(t).normalized;
                    render.tangents[i] = new Vector4(d.x, d.y, d.z, mirrored ? -t.w : t.w);
                }
                if (render.uv0.Length > 0) render.uv0[i] = uv0[v];
                if (render.uv1.Length > 0) render.uv1[i] = uv1[v];
                if (render.colors.Length > 0) render.colors[i] = colors[v];
            }
            Subset(skin, map, out render.influenceCounts, out render.influenceBones, out render.influenceWeights);
            if (normals.Length != vertices.Length)
            {
                var all = new List<int>();
                foreach (var part in render.parts) all.AddRange(part.indices);
                render.normals = Normals(render.positions, all);
            }
            asset.render = render;

            // Sim LODs.
            asset.lods.Clear();
            var colorSource = render.colors;
            if (options.simMesh)
                asset.lods.Add(FromMesh(options.simMesh, toComponent, mirrored, render, options.weldTolerance, bones.Length));
            else
            {
                var welded = Weld(render.positions, options.weldTolerance, out var weld);
                var triangles = new List<int>();
                foreach (var part in render.parts) AddTriangles(triangles, part.indices, weld);
                var lod = new ClothSimLod { positions = welded.ToArray(), triangles = triangles.ToArray() };
                var representative = new int[welded.Count];
                for (int i = weld.Length - 1; i >= 0; i--) representative[weld[i]] = i;
                var reps = new List<int>(representative.Length);
                foreach (int r in representative) reps.Add(map[r]);
                Subset(skin, reps, out lod.influenceCounts, out lod.influenceBones, out lod.influenceWeights);
                lod.normals = Normals(lod.positions, triangles);
                asset.lods.Add(lod);
            }
            if (options.extraLods != null)
                foreach (var extra in options.extraLods)
                    if (extra)
                        asset.lods.Add(FromMesh(extra, toComponent, mirrored, render, options.weldTolerance, bones.Length));

            // Max distance, per LOD from the same rule.
            Vector3 up = smr.transform.InverseTransformDirection(Vector3.up).normalized;
            float low = float.MaxValue, high = float.MinValue;
            foreach (var p in asset.lods[0].positions)
            {
                float h = Vector3.Dot(p, up);
                low = Mathf.Min(low, h);
                high = Mathf.Max(high, h);
            }
            foreach (var lod in asset.lods)
            {
                if (options.pin == ClothPinMode.None) continue;
                var values = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
                for (int i = 0; i < values.Length; i++)
                {
                    switch (options.pin)
                    {
                        case ClothPinMode.TopBand:
                        {
                            float depth = (high - Vector3.Dot(lod.positions[i], up)) / Mathf.Max(1e-5f, high - low);
                            float t = Mathf.Clamp01((depth - options.pinBand) / Mathf.Max(1e-3f, 0.35f));
                            values[i] = depth <= options.pinBand + 1e-4f ? 0 : Mathf.Max(0.02f, t) * options.maxDistance;
                            break;
                        }
                        case ClothPinMode.VertexColor:
                        {
                            int v = Nearest(render.positions, lod.positions[i]);
                            float c = colorSource.Length > 0 ? Channel(colorSource[v], options.colorChannel) : 1;
                            values[i] = c * options.maxDistance;
                            break;
                        }
                        default:
                            values[i] = options.maxDistance;
                            break;
                    }
                }
            }
        }

        public static float Channel(Color32 c, int channel) =>
            (channel == 0 ? c.r : channel == 1 ? c.g : channel == 2 ? c.b : c.a) / 255f;

        static ClothSimLod FromMesh(Mesh sim, Matrix4x4 toComponent, bool mirrored, ClothRenderData render, float tolerance, int boneCount)
        {
            var source = sim.vertices;
            var positions = new Vector3[source.Length];
            for (int i = 0; i < source.Length; i++) positions[i] = toComponent.MultiplyPoint3x4(source[i]);
            var welded = Weld(positions, tolerance, out var weld);
            var triangles = new List<int>();
            for (int s = 0; s < sim.subMeshCount; s++)
            {
                var indices = sim.GetTriangles(s);
                if (mirrored) Flip(indices);
                AddTriangles(triangles, indices, weld);
            }
            var lod = new ClothSimLod { positions = welded.ToArray(), triangles = triangles.ToArray() };
            var representative = new int[welded.Count];
            for (int i = weld.Length - 1; i >= 0; i--) representative[weld[i]] = i;
            var skin = ReadSkin(sim, boneCount);
            if (sim.GetBonesPerVertex().Length == sim.vertexCount)
                Subset(skin, representative, out lod.influenceCounts, out lod.influenceBones, out lod.influenceWeights);
            else
            {
                // No weights on the sim mesh: take those of the nearest render vertex.
                var renderSkin = new Skin
                {
                    counts = render.influenceCounts, bones = render.influenceBones, weights = render.influenceWeights,
                    starts = Starts(render.influenceCounts),
                };
                var nearest = new int[lod.positions.Length];
                for (int i = 0; i < nearest.Length; i++) nearest[i] = Nearest(render.positions, lod.positions[i]);
                Subset(renderSkin, nearest, out lod.influenceCounts, out lod.influenceBones, out lod.influenceWeights);
            }
            lod.normals = Normals(lod.positions, triangles);
            return lod;
        }

        static void Flip(int[] indices)
        {
            for (int i = 0; i + 2 < indices.Length; i += 3) (indices[i + 1], indices[i + 2]) = (indices[i + 2], indices[i + 1]);
        }

        static void AddTriangles(List<int> into, int[] indices, int[] weld)
        {
            for (int i = 0; i + 2 < indices.Length; i += 3)
            {
                int a = weld[indices[i]], b = weld[indices[i + 1]], c = weld[indices[i + 2]];
                if (a == b || b == c || a == c) continue;
                into.Add(a);
                into.Add(b);
                into.Add(c);
            }
        }

        /// <summary>Merges positions closer than the tolerance. remap[i] is vertex i's welded index.</summary>
        public static List<Vector3> Weld(Vector3[] positions, float tolerance, out int[] remap)
        {
            float cell = Mathf.Max(tolerance, 1e-6f);
            var grid = new Dictionary<Vector3Int, List<int>>();
            var welded = new List<Vector3>();
            remap = new int[positions.Length];
            for (int i = 0; i < positions.Length; i++)
            {
                var p = positions[i];
                var key = new Vector3Int(Mathf.FloorToInt(p.x / cell), Mathf.FloorToInt(p.y / cell), Mathf.FloorToInt(p.z / cell));
                int found = -1;
                for (int x = -1; x <= 1 && found < 0; x++)
                    for (int y = -1; y <= 1 && found < 0; y++)
                        for (int z = -1; z <= 1 && found < 0; z++)
                            if (grid.TryGetValue(key + new Vector3Int(x, y, z), out var list))
                                foreach (int w in list)
                                    if ((welded[w] - p).sqrMagnitude <= tolerance * tolerance)
                                    {
                                        found = w;
                                        break;
                                    }
                if (found < 0)
                {
                    found = welded.Count;
                    welded.Add(p);
                    if (!grid.TryGetValue(key, out var list)) grid[key] = list = new List<int>();
                    list.Add(found);
                }
                remap[i] = found;
            }
            return welded;
        }

        /// <summary>Area-weighted vertex normals, front face = cross(b - a, c - a).</summary>
        public static Vector3[] Normals(Vector3[] positions, IReadOnlyList<int> triangles)
        {
            var normals = new Vector3[positions.Length];
            for (int i = 0; i + 2 < triangles.Count; i += 3)
            {
                int a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
                var n = Vector3.Cross(positions[b] - positions[a], positions[c] - positions[a]);
                normals[a] += n;
                normals[b] += n;
                normals[c] += n;
            }
            for (int i = 0; i < normals.Length; i++)
                normals[i] = normals[i].sqrMagnitude > 1e-20f ? normals[i].normalized : Vector3.forward;
            return normals;
        }

        static int Nearest(Vector3[] positions, Vector3 p)
        {
            int best = 0;
            float d = float.MaxValue;
            for (int i = 0; i < positions.Length; i++)
            {
                float e = (positions[i] - p).sqrMagnitude;
                if (e < d)
                {
                    d = e;
                    best = i;
                }
            }
            return best;
        }

        static int[] Starts(byte[] counts)
        {
            var starts = new int[counts.Length];
            for (int i = 1; i < counts.Length; i++) starts[i] = starts[i - 1] + counts[i - 1];
            return starts;
        }

        static Skin ReadSkin(Mesh mesh, int boneCount)
        {
            int vertexCount = mesh.vertexCount;
            var perVertex = mesh.GetBonesPerVertex();
            var all = mesh.GetAllBoneWeights();
            var counts = new byte[vertexCount];
            var bones = new List<ushort>();
            var weights = new List<float>();
            int at = 0;
            for (int v = 0; v < vertexCount; v++)
            {
                int n = perVertex.Length == vertexCount ? perVertex[v] : 0;
                int kept = 0;
                // Unity orders weights from largest to smallest, so the first 12 are the ones to keep.
                for (int k = 0; k < n && kept < AgesClothH.AGES_CLOTH_MAX_INFLUENCES; k++)
                {
                    var w = all[at + k];
                    if (w.weight <= 0 || w.boneIndex < 0 || w.boneIndex >= boneCount) continue;
                    bones.Add((ushort)w.boneIndex);
                    weights.Add(w.weight);
                    kept++;
                }
                if (kept == 0)
                {
                    bones.Add(0);
                    weights.Add(1);
                    kept = 1;
                }
                counts[v] = (byte)kept;
                at += n;
            }
            return new Skin { counts = counts, bones = bones.ToArray(), weights = weights.ToArray(), starts = Starts(counts) };
        }

        static void Subset(Skin skin, IReadOnlyList<int> vertices, out byte[] counts, out ushort[] bones, out float[] weights)
        {
            counts = new byte[vertices.Count];
            var b = new List<ushort>();
            var w = new List<float>();
            for (int i = 0; i < vertices.Count; i++)
            {
                int v = vertices[i], at = skin.starts[v];
                counts[i] = skin.counts[v];
                for (int k = 0; k < skin.counts[v]; k++)
                {
                    b.Add(skin.bones[at + k]);
                    w.Add(skin.weights[at + k]);
                }
            }
            bones = b.ToArray();
            weights = w.ToArray();
        }
    }
}
