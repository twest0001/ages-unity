// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>A generated test character: a closed tube skinned to a two-bone chain.</summary>
    public static class FleshSampleRig
    {
        const int Sides = 16, Rings = 21;
        const float Radius = 0.15f, Length = 1f;

        public static SkinnedMeshRenderer Create(string name = "Flesh Sample")
        {
            var root = new GameObject(name);
            var upper = new GameObject("upper").transform;
            upper.SetParent(root.transform, false);
            var lower = new GameObject("lower").transform;
            lower.SetParent(upper, false);
            lower.localPosition = new Vector3(0, Length * 0.5f, 0);
            // No weights: it gives the lower bone a length, so the builder drives a core along it.
            var tip = new GameObject("tip").transform;
            tip.SetParent(lower, false);
            tip.localPosition = new Vector3(0, Length * 0.5f, 0);

            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var weights = new List<BoneWeight>();
            var triangles = new List<int>();
            for (int r = 0; r < Rings; r++)
            {
                float t = r / (float)(Rings - 1);
                float blend = Mathf.Clamp01((t - 0.4f) / 0.2f);
                for (int s = 0; s < Sides; s++)
                {
                    float a = s * Mathf.PI * 2 / Sides;
                    var n = new Vector3(Mathf.Cos(a), 0, Mathf.Sin(a));
                    positions.Add(n * Radius + new Vector3(0, t * Length, 0));
                    normals.Add(n);
                    weights.Add(Weight(blend));
                }
            }
            for (int r = 0; r + 1 < Rings; r++)
                for (int s = 0; s < Sides; s++)
                {
                    int a = r * Sides + s, b = r * Sides + (s + 1) % Sides, c = a + Sides, d = b + Sides;
                    triangles.AddRange(new[] { a, c, b, b, c, d });
                }
            for (int end = 0; end < 2; end++)
            {
                int center = positions.Count;
                positions.Add(new Vector3(0, end * Length, 0));
                normals.Add(end == 0 ? Vector3.down : Vector3.up);
                weights.Add(Weight(end));
                int ring = end * (Rings - 1) * Sides;
                for (int s = 0; s < Sides; s++)
                {
                    int a = ring + s, b = ring + (s + 1) % Sides;
                    triangles.AddRange(end == 0 ? new[] { center, a, b } : new[] { center, b, a });
                }
            }

            var mesh = new Mesh { name = name };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.boneWeights = weights.ToArray();
            mesh.SetTriangles(triangles, 0);
            mesh.bindposes = new[]
            {
                upper.worldToLocalMatrix * root.transform.localToWorldMatrix,
                lower.worldToLocalMatrix * root.transform.localToWorldMatrix,
                tip.worldToLocalMatrix * root.transform.localToWorldMatrix,
            };

            var skin = root.AddComponent<SkinnedMeshRenderer>();
            skin.sharedMesh = mesh;
            skin.bones = new[] { upper, lower, tip };
            skin.rootBone = upper;
            return skin;
        }

        static BoneWeight Weight(float lower) =>
            new BoneWeight { boneIndex0 = 0, weight0 = 1 - lower, boneIndex1 = 1, weight1 = lower };
    }
}
