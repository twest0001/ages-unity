// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Pcg.Samples
{
    /// <summary>The sample's low-poly meshes, flat shaded and generated from code.</summary>
    static class ForestMeshes
    {
        sealed class Builder
        {
            public readonly List<Vector3> vertices = new List<Vector3>();
            public readonly List<List<int>> submeshes = new List<List<int>> { new List<int>() };

            public void Triangle(Vector3 a, Vector3 b, Vector3 c)
            {
                var t = submeshes[submeshes.Count - 1];
                int n = vertices.Count;
                vertices.Add(a); vertices.Add(b); vertices.Add(c);
                t.Add(n); t.Add(n + 1); t.Add(n + 2);
            }

            /// <summary>A cone or truncated cone from y0 to y1.</summary>
            public void Cone(float y0, float y1, float r0, float r1, int sides)
            {
                for (int i = 0; i < sides; i++)
                {
                    float a0 = i * Mathf.PI * 2 / sides, a1 = (i + 1) * Mathf.PI * 2 / sides;
                    var p0 = new Vector3(Mathf.Cos(a0) * r0, y0, Mathf.Sin(a0) * r0);
                    var p1 = new Vector3(Mathf.Cos(a1) * r0, y0, Mathf.Sin(a1) * r0);
                    var q0 = new Vector3(Mathf.Cos(a0) * r1, y1, Mathf.Sin(a0) * r1);
                    var q1 = new Vector3(Mathf.Cos(a1) * r1, y1, Mathf.Sin(a1) * r1);
                    Triangle(p0, q0, p1);
                    if (r1 > 0) Triangle(p1, q0, q1);
                    Triangle(new Vector3(0, y0, 0), p0, p1);
                }
            }

            /// <summary>A noisy icosphere.</summary>
            public void Blob(Vector3 centre, Vector3 radius, float noise, ref Unity.Mathematics.Random random)
            {
                float t = (1 + Mathf.Sqrt(5)) / 2;
                var v = new List<Vector3>
                {
                    new Vector3(-1, t, 0), new Vector3(1, t, 0), new Vector3(-1, -t, 0), new Vector3(1, -t, 0),
                    new Vector3(0, -1, t), new Vector3(0, 1, t), new Vector3(0, -1, -t), new Vector3(0, 1, -t),
                    new Vector3(t, 0, -1), new Vector3(t, 0, 1), new Vector3(-t, 0, -1), new Vector3(-t, 0, 1),
                };
                int[] f =
                {
                    0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                    3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1,
                };
                for (int i = 0; i < v.Count; i++)
                    v[i] = centre + Vector3.Scale(v[i].normalized * (1 + noise * (random.NextFloat() - 0.5f)), radius);
                for (int i = 0; i < f.Length; i += 3) Triangle(v[f[i]], v[f[i + 1]], v[f[i + 2]]);
            }

            public Mesh Build(string name)
            {
                var mesh = new Mesh { name = name };
                mesh.SetVertices(vertices);
                mesh.subMeshCount = submeshes.Count;
                for (int s = 0; s < submeshes.Count; s++) mesh.SetTriangles(submeshes[s], s);
                mesh.RecalculateNormals();
                mesh.RecalculateTangents();
                mesh.RecalculateBounds();
                return mesh;
            }
        }

        public static Mesh Tree()
        {
            var b = new Builder();
            b.Cone(0, 2.2f, 0.28f, 0.2f, 7); // trunk
            b.submeshes.Add(new List<int>());
            b.Cone(1.6f, 4.2f, 1.7f, 0, 8);
            b.Cone(2.8f, 5.4f, 1.35f, 0, 8);
            b.Cone(4f, 6.4f, 0.95f, 0, 8);
            return b.Build("Tree");
        }

        public static Mesh Rock(uint seed)
        {
            var b = new Builder();
            var random = new Unity.Mathematics.Random(seed);
            b.Blob(new Vector3(0, 0.35f, 0), new Vector3(1f, 0.7f, 0.85f), 0.6f, ref random);
            return b.Build("Rock");
        }

        public static Mesh Bush(uint seed)
        {
            var b = new Builder();
            var random = new Unity.Mathematics.Random(seed);
            b.Blob(new Vector3(0, 0.55f, 0), Vector3.one * 0.7f, 0.35f, ref random);
            b.Blob(new Vector3(0.55f, 0.4f, 0.2f), Vector3.one * 0.5f, 0.35f, ref random);
            b.Blob(new Vector3(-0.45f, 0.38f, -0.25f), Vector3.one * 0.45f, 0.35f, ref random);
            return b.Build("Bush");
        }

        public static Mesh Water(float fromZ, float toZ, float halfWidth, float y)
        {
            var b = new Builder();
            for (float z = fromZ; z < toZ; z += 10)
            {
                float z1 = Mathf.Min(z + 10, toZ);
                var a = new Vector3(ForestFlight.River(z) - halfWidth, y, z);
                var c = new Vector3(ForestFlight.River(z) + halfWidth, y, z);
                var d = new Vector3(ForestFlight.River(z1) - halfWidth, y, z1);
                var e = new Vector3(ForestFlight.River(z1) + halfWidth, y, z1);
                b.Triangle(a, d, c);
                b.Triangle(c, d, e);
            }
            return b.Build("Water");
        }
    }
}
