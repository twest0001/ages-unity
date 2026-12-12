// CONTRACT FILE (lead-owned). Runtime asset produced by the Track A builder (or VGStubMeshFactory).
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// Clustered LOD DAG for one mesh. All offsets in <see cref="clusters"/> are relative to this asset's own arrays;
    /// VGScene rebases them when uploading. Invariants the builder must guarantee (VGMeshAsset.Validate checks them):
    ///  - every cluster: 1..128 triangles, 1..128 vertices, ranges inside the arrays, local indices &lt; vertexCount;
    ///  - parentLodError &gt;= lodError; parentLodSphere encloses lodSphere (radius + centre distance);
    ///  - leaves (lodLevel 0) have lodError 0; roots have parentLodError == VGConstants.InfiniteError;
    ///  - all clusters produced by one group share lodSphere/lodError; all clusters consumed by one group share parentLodSphere/parentLodError;
    ///  - at least one root exists, so the coarsest cut is always drawable;
    ///  - <see cref="bounds"/> encloses every cluster AABB of every LOD level (instance culling relies on it).
    /// </summary>
    [UnityEngine.Icon("Packages/com.twest.virtualgeometry/Editor/Icons/AgesVirtualgeometryAsset.png")]
    public sealed class VGMeshAsset : ScriptableObject
    {
        public const int CurrentFormatVersion = 1;

        [Tooltip("Version of the cluster data layout; the loader rejects versions it does not know.")]
        public int formatVersion = CurrentFormatVersion;
        [Tooltip("mesh-local AABB enclosing every cluster AABB at every LOD level")]
        public Bounds bounds;                 // mesh-local AABB enclosing every cluster AABB at every LOD level
        [Tooltip("Number of levels of detail in the cluster hierarchy; 0 is the finest.")]
        public int lodLevelCount;
        [Tooltip("Number of material slots the clusters use.")]
        public int materialSlotCount = 1;
        [Tooltip("Triangle clusters of every level of detail, with their bounds and simplification errors.")]
        public VGCluster[] clusters = System.Array.Empty<VGCluster>();
        [Tooltip("Vertices of all clusters.")]
        public VGVertex[] vertices = System.Array.Empty<VGVertex>();
        [Tooltip("Triangle corner indexes of all clusters, local to each cluster's vertices.")]
        public uint[] triangles = System.Array.Empty<uint>();

        [Tooltip("Optional coarse ordinary Mesh (e.g. a DAG root cut) for shadows and the no-VG fallback.")]
        public Mesh fallbackMesh;
        [Tooltip("Optional reference to the source mesh (compare toggle in the test scene).")]
        public Mesh sourceMesh;

        public int SourceTriangleCount;       // triangle count of the LOD 0 cut (stats)

        /// <summary>
        /// Orders the clusters by parentLodError (ties: LOD level, then the previous order). Cluster order carries no
        /// meaning otherwise, and with it the GPU culler skips, per instance, the prefix of clusters whose parent is
        /// already fine enough at that distance (VGMeshInfo.SortedByParentError). The builder, the .vgeo importer and
        /// the stub factory call this.
        /// </summary>
        public void SortClustersForCulling()
        {
            if (IsSortedForCulling(clusters)) return;
            var order = new int[clusters.Length];
            for (int i = 0; i < order.Length; i++) order[i] = i;
            var c = clusters;
            System.Array.Sort(order, (a, b) =>
            {
                int k = c[a].parentLodError.CompareTo(c[b].parentLodError);
                if (k == 0) k = c[a].LodLevel.CompareTo(c[b].LodLevel);
                return k != 0 ? k : a.CompareTo(b);
            });
            var sorted = new VGCluster[c.Length];
            for (int i = 0; i < order.Length; i++) sorted[i] = c[order[i]];
            clusters = sorted;
        }

        public static bool IsSortedForCulling(VGCluster[] c)
        {
            for (int i = 1; i < c.Length; i++)
                if (!(c[i - 1].parentLodError <= c[i].parentLodError)) return false;
            return true;
        }

        /// <summary>Returns null if valid, else a description of the first violation.</summary>
        public string Validate()
        {
            if (formatVersion != CurrentFormatVersion) return $"formatVersion {formatVersion} != {CurrentFormatVersion}";
            if (clusters == null || clusters.Length == 0) return "no clusters";
            bool hasRoot = false;
            for (int i = 0; i < clusters.Length; i++)
            {
                var c = clusters[i];
                int vc = c.VertexCount, tc = c.TriangleCount;
                if (vc < 1 || vc > VGConstants.MaxClusterVertices) return $"cluster {i}: vertexCount {vc}";
                if (tc < 1 || tc > VGConstants.MaxClusterTriangles) return $"cluster {i}: triangleCount {tc}";
                if (c.vertexOffset + vc > vertices.Length) return $"cluster {i}: vertex range out of bounds";
                if (c.triangleOffset + tc > triangles.Length) return $"cluster {i}: triangle range out of bounds";
                for (int t = 0; t < tc; t++)
                {
                    VGPacking.UnpackTriangle(triangles[c.triangleOffset + t], out int a, out int b, out int d);
                    if (a >= vc || b >= vc || d >= vc) return $"cluster {i}: triangle {t} index out of range";
                }
                if (c.parentLodError < c.lodError) return $"cluster {i}: parentLodError < lodError";
                float dist = Vector3.Distance(c.parentLodSphere, c.lodSphere); // xyz only (w ignored by Vector3 conversion)
                if (dist + c.lodSphere.w > c.parentLodSphere.w * 1.0001f + 1e-5f) return $"cluster {i}: parentLodSphere does not enclose lodSphere";
                if (c.LodLevel == 0 && c.lodError != 0f) return $"cluster {i}: leaf with non-zero lodError";
                if (c.parentLodError >= VGConstants.InfiniteError) hasRoot = true;
                float tol = 1e-4f * bounds.extents.magnitude + 1e-6f;
                Vector3 cMin = c.boundsCenter - c.boundsExtents, cMax = c.boundsCenter + c.boundsExtents, bMin = bounds.min, bMax = bounds.max;
                for (int ax = 0; ax < 3; ax++)
                    if (cMin[ax] < bMin[ax] - tol || cMax[ax] > bMax[ax] + tol) return $"cluster {i}: AABB not inside asset bounds";
            }
            return hasRoot ? null : "no root cluster (parentLodError == InfiniteError)";
        }
    }
}
