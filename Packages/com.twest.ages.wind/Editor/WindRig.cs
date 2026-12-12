// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Wind.Editor
{
    /// <summary>
    /// A mesh with a skeleton ordered parent-first, in mesh space: what the bake
    /// reads. Built from a skinned prefab, or from a static grass mesh by the
    /// auto-rig (bones up the local Y axis, weights blended by height).
    /// </summary>
    internal sealed class WindRig
    {
        public Mesh source;
        public string[] boneNames;
        public int[] parents;
        public Vector3[] bonePositions;
        public Quaternion[] boneRotations;
        public Vector4[] vertexBones;   // indices into the parent-first order
        public Vector4[] vertexWeights;
        public byte[] triangleMaterials; // AGES_WIND_TRIANGLE_*

        public static WindRig FromSkinnedPrefab(GameObject prefab)
        {
            var renderer = prefab.GetComponentInChildren<SkinnedMeshRenderer>();
            if (!renderer || !renderer.sharedMesh) throw new InvalidOperationException("The prefab has no SkinnedMeshRenderer with a mesh.");
            var mesh = renderer.sharedMesh;
            var bones = renderer.bones;
            var bindposes = mesh.bindposes;
            int n = bones.Length;
            if (n == 0 || bindposes.Length != n) throw new InvalidOperationException("The skinned mesh has no usable skeleton.");
            if (n > AgesWindH.AGES_WIND_MAX_BONES) throw new InvalidOperationException($"{n} bones; the limit is {AgesWindH.AGES_WIND_MAX_BONES}.");

            var index = new Dictionary<Transform, int>(n);
            for (int i = 0; i < n; i++)
            {
                if (!bones[i]) throw new InvalidOperationException($"Bone {i} is missing.");
                index[bones[i]] = i;
            }
            var parentOf = new int[n];
            var children = new List<int>[n];
            int root = -1;
            for (int i = 0; i < n; i++)
            {
                int parent = -1;
                for (var t = bones[i].parent; t && parent < 0; t = t.parent)
                    if (index.TryGetValue(t, out int p)) parent = p;
                parentOf[i] = parent;
                if (parent < 0)
                {
                    if (root >= 0) throw new InvalidOperationException($"Two root bones: {bones[root].name} and {bones[i].name}.");
                    root = i;
                }
                else (children[parent] ??= new List<int>()).Add(i);
            }

            // Breadth first from the root puts parents before children.
            var order = new List<int>(n) { root };
            for (int k = 0; k < order.Count; k++)
                if (children[order[k]] != null) order.AddRange(children[order[k]]);
            var newIndex = new int[n];
            for (int k = 0; k < order.Count; k++) newIndex[order[k]] = k;

            var rig = new WindRig
            {
                source = mesh,
                boneNames = new string[n],
                parents = new int[n],
                bonePositions = new Vector3[n],
                boneRotations = new Quaternion[n],
            };
            for (int k = 0; k < n; k++)
            {
                int i = order[k];
                var toMesh = bindposes[i].inverse;
                rig.boneNames[k] = bones[i].name;
                rig.parents[k] = parentOf[i] < 0 ? -1 : newIndex[parentOf[i]];
                rig.bonePositions[k] = toMesh.GetPosition();
                rig.boneRotations[k] = toMesh.rotation;
            }

            var weights = mesh.boneWeights;
            if (weights.Length != mesh.vertexCount) throw new InvalidOperationException("The mesh has no bone weights.");
            rig.vertexBones = new Vector4[weights.Length];
            rig.vertexWeights = new Vector4[weights.Length];
            for (int v = 0; v < weights.Length; v++)
            {
                var w = weights[v];
                float sum = Mathf.Max(w.weight0 + w.weight1 + w.weight2 + w.weight3, 1e-6f);
                rig.vertexBones[v] = new Vector4(newIndex[w.boneIndex0], newIndex[w.boneIndex1], newIndex[w.boneIndex2], newIndex[w.boneIndex3]);
                rig.vertexWeights[v] = new Vector4(w.weight0, w.weight1, w.weight2, w.weight3) / sum;
            }

            rig.triangleMaterials = Materials(mesh, renderer.sharedMaterials);
            return rig;
        }

        public static WindRig FromGrass(Mesh mesh, int boneCount, Material[] materials = null)
        {
            if (!mesh) throw new InvalidOperationException("No mesh to rig.");
            var bounds = mesh.bounds;
            float height = bounds.size.y;
            if (height <= 0f) throw new InvalidOperationException("The mesh has no height along local Y.");
            boneCount = Mathf.Clamp(boneCount, 2, 16);

            var rig = new WindRig
            {
                source = mesh,
                boneNames = new string[boneCount],
                parents = new int[boneCount],
                bonePositions = new Vector3[boneCount],
                boneRotations = new Quaternion[boneCount],
            };
            for (int i = 0; i < boneCount; i++)
            {
                rig.boneNames[i] = $"grass_{i}";
                rig.parents[i] = i - 1;
                rig.bonePositions[i] = new Vector3(bounds.center.x, bounds.min.y + height * i / boneCount, bounds.center.z);
                rig.boneRotations[i] = Quaternion.identity;
            }
            var vertices = mesh.vertices;
            rig.vertexBones = new Vector4[vertices.Length];
            rig.vertexWeights = new Vector4[vertices.Length];
            for (int v = 0; v < vertices.Length; v++)
            {
                float t = (vertices[v].y - bounds.min.y) / height * boneCount - 0.5f;
                int a = Mathf.Clamp(Mathf.FloorToInt(t), 0, boneCount - 1);
                int b = Mathf.Min(a + 1, boneCount - 1);
                float w = Mathf.Clamp01(t - a);
                rig.vertexBones[v] = new Vector4(a, b, 0, 0);
                rig.vertexWeights[v] = new Vector4(1f - w, w, 0, 0);
            }
            rig.triangleMaterials = Materials(mesh, materials);
            return rig;
        }

        // A submesh whose material name mentions leaves is leaf; the bake decides the rest.
        static byte[] Materials(Mesh mesh, Material[] materials)
        {
            var result = new List<byte>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                bool leaf = materials != null && s < materials.Length && materials[s] &&
                            materials[s].name.IndexOf("leaf", StringComparison.OrdinalIgnoreCase) >= 0;
                var kind = (byte)(leaf ? AgesWindH.AGES_WIND_TRIANGLE_LEAF : AgesWindH.AGES_WIND_TRIANGLE_AUTO);
                int triangles = (int)(mesh.GetIndexCount(s) / 3);
                for (int t = 0; t < triangles; t++) result.Add(kind);
            }
            return result.ToArray();
        }

        public int[] Triangles()
        {
            var result = new List<int>();
            for (int s = 0; s < source.subMeshCount; s++) result.AddRange(source.GetTriangles(s));
            return result.ToArray();
        }
    }
}
