// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>
    /// Turns a mesh into the plane set of a convex collider: outward normals from the faces
    /// that bound the vertex set, each offset to the furthest vertex, so the result always
    /// contains the mesh (it is exact for a convex mesh).
    /// </summary>
    public static class ClothHull
    {
        public struct Hull
        {
            /// <summary>(normal, distance): inside when dot(n, p) - d &lt;= 0.</summary>
            public Vector4[] planes;
            /// <summary>Surface points, at most 256; empty if the mesh has more.</summary>
            public Vector3[] points;
        }

        public static bool TryBuild(Mesh mesh, Vector3 scale, out Hull hull)
        {
            hull = default;
            if (!mesh || !mesh.isReadable && Application.isPlaying) return false;
            var vertices = mesh.vertices;
            var triangles = mesh.triangles;
            if (vertices.Length < 4) return false;
            for (int i = 0; i < vertices.Length; i++) vertices[i] = Vector3.Scale(vertices[i], scale);
            bool mirrored = scale.x * scale.y * scale.z < 0;

            var welded = ClothBuilder.Weld(vertices, 1e-5f, out _);
            var faces = new List<Vector3>();
            for (int i = 0; i + 2 < triangles.Length; i += 3)
            {
                var a = vertices[triangles[i]];
                var n = Vector3.Cross(vertices[triangles[i + 1]] - a, vertices[triangles[i + 2]] - a);
                if (mirrored) n = -n;
                float length = n.magnitude;
                if (length > 1e-12f) faces.Add(n / length);
            }
            if (faces.Count < 4) return false;

            // Merge similar normals, loosening the angle until the plane limit is met.
            List<Vector3> normals = null;
            for (float cos = 0.9999f; cos > 0.5f; cos -= 0.02f)
            {
                normals = new List<Vector3>();
                foreach (var f in faces)
                {
                    bool known = false;
                    foreach (var n in normals)
                        if (Vector3.Dot(n, f) >= cos)
                        {
                            known = true;
                            break;
                        }
                    if (!known) normals.Add(f);
                    if (normals.Count > AgesClothH.AGES_CLOTH_MAX_CONVEX_PLANES) break;
                }
                if (normals.Count <= AgesClothH.AGES_CLOTH_MAX_CONVEX_PLANES) break;
            }
            if (normals == null || normals.Count < 4 || normals.Count > AgesClothH.AGES_CLOTH_MAX_CONVEX_PLANES) return false;

            hull.planes = new Vector4[normals.Count];
            for (int i = 0; i < normals.Count; i++)
            {
                float d = float.MinValue;
                foreach (var p in welded) d = Mathf.Max(d, Vector3.Dot(normals[i], p));
                hull.planes[i] = new Vector4(normals[i].x, normals[i].y, normals[i].z, d);
            }
            hull.points = welded.Count <= AgesClothH.AGES_CLOTH_MAX_CONVEX_POINTS ? welded.ToArray() : System.Array.Empty<Vector3>();
            return true;
        }
    }
}
