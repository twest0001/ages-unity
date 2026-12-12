// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>Fills a FleshAsset from a skinned mesh: tet mesh, weights and the bone-driven core.</summary>
    public static class FleshBuilder
    {
        /// <summary>
        /// Tetrahedralizes the closed surface, copies each tet vertex's weights from the nearest
        /// surface vertex and drives the vertices within <paramref name="coreRadius"/> of a bone.
        /// </summary>
        public static void Build(FleshAsset asset, SkinnedMeshRenderer skin, float cellSize, float coreRadius,
            FleshAsset tetMesh = null)
        {
            var mesh = skin.sharedMesh;
            if (!mesh) throw new InvalidOperationException("the renderer has no mesh");
            var surface = mesh.vertices;
            var sourceWeights = mesh.boneWeights;
            var bones = skin.bones;
            var bind = mesh.bindposes;
            if (bones.Length == 0 || bind.Length != bones.Length || sourceWeights.Length != surface.Length)
                throw new InvalidOperationException("the mesh is not skinned");

            Vector3[] positions;
            int[] tets;
            if (tetMesh) // an imported tet mesh in the renderer's bind space
            {
                if (tetMesh.TetCount == 0) throw new InvalidOperationException("the tet mesh asset is empty");
                positions = (Vector3[])tetMesh.positions.Clone();
                tets = (int[])tetMesh.tets.Clone();
            }
            else FleshCook.Tetrahedralize(surface, mesh.triangles, cellSize, false, out positions, out tets);

            var boneNames = new string[bones.Length];
            var componentBind = new Matrix4x4[bones.Length];
            var heads = new Vector3[bones.Length];
            for (int i = 0; i < bones.Length; i++)
            {
                if (!bones[i]) throw new InvalidOperationException($"bone {i} of the renderer is missing");
                boneNames[i] = bones[i].name;
                componentBind[i] = bind[i].inverse;
                heads[i] = componentBind[i].GetColumn(3);
            }

            var weights = new BoneWeight[positions.Length];
            var kinematic = new float[positions.Length];
            for (int v = 0; v < positions.Length; v++)
            {
                var p = positions[v];
                int nearest = 0;
                float best = float.MaxValue;
                for (int i = 0; i < surface.Length; i++)
                {
                    float d = (surface[i] - p).sqrMagnitude;
                    if (d < best) { best = d; nearest = i; }
                }
                weights[v] = sourceWeights[nearest];
                for (int b = 0; b < bones.Length; b++)
                {
                    // A bone is the segment to each child bone, or a point when it has none.
                    bool hasChild = false;
                    for (int c = 0; c < bones.Length; c++)
                    {
                        if (bones[c].parent != bones[b]) continue;
                        hasChild = true;
                        if (SegmentDistance(p, heads[b], heads[c]) <= coreRadius) kinematic[v] = 1;
                    }
                    if (!hasChild && Vector3.Distance(p, heads[b]) <= coreRadius) kinematic[v] = 1;
                }
            }

            asset.renderMesh = mesh;
            asset.positions = positions;
            asset.tets = tets;
            asset.weights = weights;
            asset.kinematic = kinematic;
            asset.stiffnessMap = Array.Empty<float>();
            asset.boneNames = boneNames;
            asset.bindPoses = componentBind;
            asset.muscles.Clear();
            asset.attachments.Clear();
        }

        /// <summary>
        /// Adds a muscle between two points of the bind pose (component space): its ends are the
        /// vertices within <paramref name="radius"/> of each point, its body the tetrahedra whose
        /// centre is within that radius of the line between them. The caller cooks again.
        /// </summary>
        public static FleshMuscle AddMuscle(FleshAsset asset, string name, Vector3 origin, Vector3 insertion, float radius)
        {
            var from = new List<int>();
            var to = new List<int>();
            var body = new List<int>();
            for (int v = 0; v < asset.positions.Length; v++)
            {
                if (Vector3.Distance(asset.positions[v], origin) <= radius) from.Add(v);
                else if (Vector3.Distance(asset.positions[v], insertion) <= radius) to.Add(v);
            }
            for (int t = 0; t < asset.TetCount; t++)
            {
                var centre = (asset.positions[asset.tets[t * 4]] + asset.positions[asset.tets[t * 4 + 1]] +
                              asset.positions[asset.tets[t * 4 + 2]] + asset.positions[asset.tets[t * 4 + 3]]) * 0.25f;
                if (SegmentDistance(centre, origin, insertion) <= radius) body.Add(t);
            }
            if (from.Count == 0 || to.Count == 0 || body.Count == 0)
                throw new InvalidOperationException("the muscle reaches no vertices: raise the radius or move its ends");
            var muscle = new FleshMuscle
            {
                name = name, originVertices = from.ToArray(), insertionVertices = to.ToArray(), tets = body.ToArray(),
            };
            asset.muscles.Add(muscle);
            return muscle;
        }

        static float SegmentDistance(Vector3 p, Vector3 a, Vector3 b)
        {
            var d = b - a;
            float t = d.sqrMagnitude > 0 ? Mathf.Clamp01(Vector3.Dot(p - a, d) / d.sqrMagnitude) : 0;
            return Vector3.Distance(p, a + d * t);
        }
    }
}
