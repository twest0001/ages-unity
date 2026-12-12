// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Geometry
{
    [Serializable]
    public sealed class LodLevel
    {
        [Tooltip("Triangles to keep, as a percentage of the original.")]
        [Range(0.1f, 100)] public float trianglePercent = 50;
        [Tooltip("Show this level while the object covers at least this fraction of the screen height.")]
        [Range(0, 1)] public float screenHeight = 0.3f;

        public LodLevel() { }

        public LodLevel(float trianglePercent, float screenHeight)
        {
            this.trianglePercent = trianglePercent;
            this.screenHeight = screenHeight;
        }
    }

    /// <summary>Simplified versions of a mesh for an LODGroup.</summary>
    public static class GeometryLods
    {
        public static List<LodLevel> DefaultLevels() => new List<LodLevel>
        {
            new LodLevel(50, 0.4f), new LodLevel(25, 0.2f), new LodLevel(10, 0.08f), new LodLevel(2, 0.02f),
        };

        /// <summary>
        /// One mesh per level, simplified from the original (not from the level above).
        /// Reports are in the same order; a failed level has no mesh.
        /// </summary>
        public static Mesh[] Generate(AgesMesh source, IReadOnlyList<LodLevel> levels, string name,
                                      out GeometryReport[] reports, bool parallel = true)
        {
            var meshes = new Mesh[levels.Count];
            reports = new GeometryReport[levels.Count];
            int triangles = source.TriangleCount;
            using (var work = new AgesMesh())
            {
                for (int i = 0; i < levels.Count; i++)
                {
                    work.CopyFrom(source);
                    var o = GeometryDefaults.Simplify(Mathf.Max(4, Mathf.RoundToInt(triangles * levels[i].trianglePercent / 100f)));
                    using (var request = AgesGeometry.Simplify(work, o)) reports[i] = request.Execute(parallel);
                    if (!reports[i].Succeeded) continue;
                    meshes[i] = new Mesh { name = $"{name}_LOD{i + 1}" };
                    work.ToMesh(meshes[i]);
                }
            }
            return meshes;
        }
    }
}
