// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Procedural fur on a mesh surface, so samples need no third-party assets.
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Hair.Editor
{
    public static class HairGenerator
    {
        const string Menu = "Tools/AGES/Hair/Create Hair On Selected Mesh";

        [MenuItem(Menu)]
        [AgesTool(HairSystem.Package, "Create Hair On Selected Mesh", Description = "Grows a fur groom on the selected mesh.")]
        public static void CreateOnSelection()
        {
            var go = Selection.activeGameObject;
            Mesh mesh = go == null ? null
                : go.TryGetComponent(out SkinnedMeshRenderer skinned) ? skinned.sharedMesh
                : go.TryGetComponent(out MeshFilter filter) ? filter.sharedMesh : null;
            if (mesh == null)
            {
                Debug.LogWarning("[ages:hair] Select a GameObject with a mesh first.");
                return;
            }
            var groom = Grow(mesh, 4000, 0.05f, 8, 1);
            string path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Hair"), mesh.name + "_Hair");
            AssetDatabase.CreateAsset(groom, path);
            HairEditing.Cook(groom, groom.Cook);
            Selection.activeObject = groom;
        }

        /// <summary>Strands along the surface normal, rooted by area-weighted sampling.</summary>
        public static AgesHairGroom Grow(Mesh mesh, int strands, float length, int points, int seed)
        {
            var vertices = mesh.vertices;
            var triangles = mesh.triangles;
            var areas = new float[triangles.Length / 3];
            float total = 0f;
            for (int t = 0; t < areas.Length; t++)
            {
                Vector3 a = vertices[triangles[t * 3]], b = vertices[triangles[t * 3 + 1]], c = vertices[triangles[t * 3 + 2]];
                total += Vector3.Cross(b - a, c - a).magnitude;
                areas[t] = total;
            }

            var random = new System.Random(seed);
            var positions = new List<Vector3>(strands * points);
            var offsets = new List<int>(strands + 1) { 0 };
            for (int s = 0; s < strands && total > 0f; s++)
            {
                int t = System.Array.BinarySearch(areas, (float)random.NextDouble() * total);
                if (t < 0) t = Mathf.Min(~t, areas.Length - 1);
                Vector3 a = vertices[triangles[t * 3]], b = vertices[triangles[t * 3 + 1]], c = vertices[triangles[t * 3 + 2]];
                float u = Mathf.Sqrt((float)random.NextDouble()), v = (float)random.NextDouble();
                Vector3 root = a * (1f - u) + b * (u * (1f - v)) + c * (u * v);
                Vector3 normal = Vector3.Cross(b - a, c - a).normalized;
                for (int k = 0; k < points; k++) positions.Add(root + normal * (length * k / (points - 1)));
                offsets.Add(positions.Count);
            }

            var groom = ScriptableObject.CreateInstance<AgesHairGroom>();
            groom.positions = positions.ToArray();
            groom.curveOffsets = offsets.ToArray();
            return groom;
        }
    }
}
