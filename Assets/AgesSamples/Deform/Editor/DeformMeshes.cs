// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The sample's procedural meshes.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Samples.Deform
{
    static class DeformMeshes
    {
        public static Mesh Grid(int columns, int rows, Func<float, float, Vector3> position,
            Func<float, float, Vector3> normal, bool flip = false)
        {
            var vertices = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var indices = new List<int>();
            for (int r = 0; r <= rows; r++)
                for (int c = 0; c <= columns; c++)
                {
                    float u = c / (float)columns, v = r / (float)rows;
                    vertices.Add(position(u, v));
                    normals.Add(normal(u, v).normalized);
                    uvs.Add(new Vector2(u, v));
                }
            for (int r = 0; r < rows; r++)
                for (int c = 0; c < columns; c++)
                {
                    int a = r * (columns + 1) + c, b = a + columns + 1;
                    if (flip) indices.AddRange(new[] { a, a + 1, b, a + 1, b + 1, b });
                    else indices.AddRange(new[] { a, b, a + 1, a + 1, b, b + 1 });
                }
            var mesh = new Mesh { name = "grid" };
            mesh.SetVertices(vertices);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(indices, 0);
            mesh.RecalculateBounds();
            return mesh;
        }

        static Vector3 Direction(float u, float v)
        {
            float around = u * Mathf.PI * 2f, up = (v - 0.5f) * Mathf.PI * 0.998f;
            return new Vector3(Mathf.Cos(up) * Mathf.Cos(around), Mathf.Sin(up), Mathf.Cos(up) * Mathf.Sin(around));
        }

        /// <summary>A closed surface given by the position in each direction, with matching normals.</summary>
        public static Mesh Surface(int columns, int rows, Func<Vector3, Vector3> shape) =>
            Grid(columns, rows, (u, v) => shape(Direction(u, v)), (u, v) => Normal(shape, Direction(u, v)));

        public static Vector3 Normal(Func<Vector3, Vector3> shape, Vector3 d)
        {
            var a = Vector3.Cross(d, Mathf.Abs(d.y) < 0.99f ? Vector3.up : Vector3.right).normalized;
            var b = Vector3.Cross(d, a);
            const float e = 0.002f;
            var da = shape((d + a * e).normalized) - shape((d - a * e).normalized);
            var db = shape((d + b * e).normalized) - shape((d - b * e).normalized);
            // Normalised first: Vector3.normalized gives zero for a product this small.
            var n = Vector3.Cross(da.normalized, db.normalized).normalized;
            return Vector3.Dot(n, d) < 0f ? -n : n;
        }

        /// <summary>One blend shape per target shape of the same surface, as deltas from the base.</summary>
        public static void AddShape(Mesh mesh, string name, int columns, int rows, Func<Vector3, Vector3> shape)
        {
            var target = Surface(columns, rows, shape);
            var positions = target.vertices;
            var normals = target.normals;
            var basePositions = mesh.vertices;
            var baseNormals = mesh.normals;
            for (int i = 0; i < positions.Length; i++)
            {
                positions[i] -= basePositions[i];
                normals[i] -= baseNormals[i];
            }
            mesh.AddBlendShapeFrame(name, 100f, positions, normals, null);
            UnityEngine.Object.DestroyImmediate(target);
        }

        /// <summary>A tapered tube up +y, weighted between the two nearest of a chain of bones.</summary>
        public static Mesh Tube(float height, float radius, int segments, int rings, int bones)
        {
            var mesh = Grid(segments, rings,
                (u, v) => Ring(u) * (radius * (1f - 0.72f * v) * (v > 0.985f ? 0.4f : 1f) *
                          (1f + 0.07f * Mathf.Pow(Mathf.Abs(Mathf.Sin(v * bones * Mathf.PI)), 4f))) +
                          Vector3.up * (v * height),
                (u, v) => Ring(u) + Vector3.up * 0.1f);
            var weights = new BoneWeight[mesh.vertexCount];
            var vertices = mesh.vertices;
            for (int i = 0; i < weights.Length; i++)
            {
                float at = Mathf.Clamp(vertices[i].y / height * bones - 0.5f, 0f, bones - 1.001f);
                int low = (int)at;
                float t = at - low;
                weights[i] = t < 0.5f
                    ? new BoneWeight { boneIndex0 = low, weight0 = 1f - t, boneIndex1 = low + 1, weight1 = t }
                    : new BoneWeight { boneIndex0 = low + 1, weight0 = t, boneIndex1 = low, weight1 = 1f - t };
            }
            mesh.boneWeights = weights;
            var bind = new Matrix4x4[bones];
            for (int b = 0; b < bones; b++) bind[b] = Matrix4x4.Translate(new Vector3(0, -b * height / bones, 0));
            mesh.bindposes = bind;
            return mesh;
        }

        static Vector3 Ring(float u) => new Vector3(Mathf.Cos(u * Mathf.PI * 2f), 0f, Mathf.Sin(u * Mathf.PI * 2f));
    }
}
