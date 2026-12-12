// CONTRACT FILE (lead-owned). Procedural stand-in for Track A: a heightfield patch with a real multi-level DAG.
// Level l clusters are 8x8 grid cells (128 triangles, 81 vertices); one level-(l+1) cluster covers 2x2 level-l clusters
// (that 2x2 set is the "group"). Errors grow with cell size and spheres enclose their children, so the asset passes
// VGMeshAsset.Validate(). LOD transitions show T-junction cracks (no border locking) - acceptable for a stub.
using System.Collections.Generic;
using UnityEngine;

namespace VirtualGeometry
{
    public static class VGStubMeshFactory
    {
        const int Cells = 8; // per cluster side -> 8*8*2 = 128 triangles

        /// <param name="levels">1..8. levels=5 -> 256 leaf clusters (32768 triangles), 341 clusters total.</param>
        public static VGMeshAsset CreateTerrainDag(int levels = 5, float size = 32f, float amplitude = 2f)
        {
            levels = Mathf.Clamp(levels, 1, 8);
            var asset = ScriptableObject.CreateInstance<VGMeshAsset>();
            asset.name = $"VGStubTerrain_L{levels}";
            var clusters = new List<VGCluster>();
            var verts = new List<VGVertex>();
            var tris = new List<uint>();
            var levelStart = new int[levels];
            float freq = 2f * Mathf.PI * 4f / size;
            float H(float x, float z) => amplitude * (Mathf.Sin(x * freq) * Mathf.Cos(z * freq * 0.7f) + 0.35f * Mathf.Sin(x * freq * 3.1f + z * freq * 2.3f));
            float leafCell = size / (Cells << (levels - 1));
            Bounds total = default;

            for (int l = 0; l < levels; l++)
            {
                levelStart[l] = clusters.Count;
                int perSide = 1 << (levels - 1 - l);
                float cell = size / (Cells * perSide);
                for (int cz = 0; cz < perSide; cz++)
                for (int cx = 0; cx < perSide; cx++)
                {
                    int vBase = verts.Count, tBase = tris.Count;
                    Vector3 min = Vector3.positiveInfinity, max = Vector3.negativeInfinity;
                    for (int j = 0; j <= Cells; j++)
                    for (int i = 0; i <= Cells; i++)
                    {
                        float x = -0.5f * size + (cx * Cells + i) * cell;
                        float z = -0.5f * size + (cz * Cells + j) * cell;
                        var p = new Vector3(x, H(x, z), z);
                        float e = leafCell * 0.5f;
                        var n = new Vector3(-(H(x + e, z) - H(x - e, z)) / (2f * e), 1f, -(H(x, z + e) - H(x, z - e)) / (2f * e)).normalized;
                        verts.Add(new VGVertex { position = p, normalOct = VGPacking.EncodeOctNormal(n), uv = new Vector2(x / size + 0.5f, z / size + 0.5f) });
                        min = Vector3.Min(min, p); max = Vector3.Max(max, p);
                    }
                    for (int j = 0; j < Cells; j++)
                    for (int i = 0; i < Cells; i++)
                    {
                        int v00 = j * (Cells + 1) + i, v10 = v00 + 1, v01 = v00 + Cells + 1, v11 = v01 + 1;
                        tris.Add(VGPacking.PackTriangle(v00, v01, v11)); // clockwise seen from +Y (Unity front face)
                        tris.Add(VGPacking.PackTriangle(v00, v11, v10));
                    }
                    var b = new Bounds((min + max) * 0.5f, max - min);
                    if (clusters.Count == 0) total = b; else total.Encapsulate(b); // all levels (VGMeshAsset.bounds contract)
                    Vector4 sphere = new Vector4(b.center.x, b.center.y, b.center.z, b.extents.magnitude);
                    float error = 0f;
                    uint group = VGConstants.InvalidIndex;
                    if (l > 0)
                    {
                        // Group = the 2x2 children; this cluster's lod sphere/error must dominate theirs.
                        var spheres = new List<Vector4> { sphere };
                        int childPerSide = perSide * 2;
                        for (int dz = 0; dz < 2; dz++)
                        for (int dx = 0; dx < 2; dx++)
                        {
                            var child = clusters[levelStart[l - 1] + (cz * 2 + dz) * childPerSide + (cx * 2 + dx)];
                            spheres.Add(child.lodSphere);
                            error = Mathf.Max(error, child.lodError);
                        }
                        sphere = Enclose(spheres);
                        error = Mathf.Max(error, 0.25f * cell);
                        group = (uint)clusters.Count;
                    }
                    clusters.Add(new VGCluster
                    {
                        boundsCenter = b.center, boundsExtents = b.extents,
                        vertexOffset = (uint)vBase, triangleOffset = (uint)tBase,
                        lodSphere = sphere, lodError = error,
                        parentLodSphere = sphere, parentLodError = VGConstants.InfiniteError, // patched by the parent below
                        counts = VGCluster.PackCounts((Cells + 1) * (Cells + 1), Cells * Cells * 2),
                        info = VGCluster.PackInfo(l, 0),
                        groupIndex = group,
                    });
                    if (l > 0)
                    {
                        int self = clusters.Count - 1, childPerSide = perSide * 2;
                        for (int dz = 0; dz < 2; dz++)
                        for (int dx = 0; dx < 2; dx++)
                        {
                            int ci = levelStart[l - 1] + (cz * 2 + dz) * childPerSide + (cx * 2 + dx);
                            var c = clusters[ci];
                            c.parentLodSphere = clusters[self].lodSphere;
                            c.parentLodError = clusters[self].lodError;
                            clusters[ci] = c;
                        }
                    }
                }
            }

            asset.bounds = total;
            asset.lodLevelCount = levels;
            asset.materialSlotCount = 1;
            asset.clusters = clusters.ToArray();
            asset.vertices = verts.ToArray();
            asset.triangles = tris.ToArray();
            asset.SourceTriangleCount = (Cells << (levels - 1)) * (Cells << (levels - 1)) * 2;
            asset.SortClustersForCulling();
            return asset;
        }

        static Vector4 Enclose(List<Vector4> spheres)
        {
            Vector3 min = Vector3.positiveInfinity, max = Vector3.negativeInfinity;
            foreach (var s in spheres)
            {
                min = Vector3.Min(min, (Vector3)s - Vector3.one * s.w);
                max = Vector3.Max(max, (Vector3)s + Vector3.one * s.w);
            }
            Vector3 c = (min + max) * 0.5f;
            float r = 0f;
            foreach (var s in spheres) r = Mathf.Max(r, Vector3.Distance(c, s) + s.w);
            return new Vector4(c.x, c.y, c.z, r * 1.0001f);
        }
    }
}
