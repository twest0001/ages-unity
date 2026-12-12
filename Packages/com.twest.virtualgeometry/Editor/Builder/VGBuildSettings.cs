namespace VirtualGeometry.EditorTools
{
    public sealed class VGBuildSettings
    {
        /// <summary>Triangle ratio each group is simplified to.</summary>
        public float simplifyRatio = 0.5f;
        /// <summary>Target clusters per group (the partitioner may exceed it by about a third).</summary>
        public int groupSize = 8;
        /// <summary>Lock vertices shared between groups. Turning this off produces cracks between LODs.</summary>
        public bool lockBorders = true;
        /// <summary>A group whose result keeps more than this fraction of its triangles is carried forward unchanged.</summary>
        public float stuckRatio = 0.85f;
        /// <summary>
        /// Retry a stuck group with collapses across normal seams (and removal of tiny disconnected parts). Meshes whose
        /// normals are split at every vertex (faceted exports) otherwise never simplify: every edge is a seam, the DAG
        /// stops at LOD 0 and far instances draw all of their leaf clusters. UV seams keep their topology in the retry
        /// (meshoptimizer's Protect flag): a collapse across one would stretch a triangle over two UV islands, which
        /// smears trim sheets and atlases (every face of a coarse LOD showing one wrong patch at a wrong scale).
        /// </summary>
        public bool simplifyAcrossSeams = true;
        /// <summary>
        /// Old behaviour, off by default: when the protected retry is stuck too, collapse across UV seams as well. More
        /// LOD levels for per-face-UV meshes at the price of smeared textures in their coarse levels.
        /// </summary>
        public bool collapseUvSeams;
        /// <summary>
        /// Masked (alpha-tested) material slots, by submesh index; <see cref="masked"/> marks every slot. A masked slot keeps
        /// its open borders (a leaf card is all border: collapsing along it shrinks the card into a sliver, the single-pixel
        /// speckles of far foliage) and is never pruned (which deletes whole cards). Its UV seams are protected like every
        /// slot's. Coarse levels keep LOD 0's alpha-tested coverage; the DAG stops early for card-only meshes (their far
        /// instances draw more clusters), while connected masked geometry still simplifies inside its outline.
        /// </summary>
        public bool[] maskedSlots;
        public bool masked;

        public bool IsMasked(int slot) => masked || (maskedSlots != null && slot >= 0 && slot < maskedSlots.Length && maskedSlots[slot]);
        /// <summary>Store tangents (the source mesh's, or generated with meshoptimizer when it has UVs but none) for normal maps.</summary>
        public bool tangents = true;
        /// <summary>Simplifier attribute weights (0 = positions only).</summary>
        public float normalWeight = 0.5f;
        public float uvWeight = 0f;
        /// <summary>Cluster builder: preferred minimum triangles and SAH-versus-fill trade-off.</summary>
        public int minClusterTriangles = 96;
        public float fillWeight = 0.5f;
        /// <summary>
        /// Once a material slot is down to one root cluster, keep simplifying that root (one more level each time,
        /// halving its triangles) until it has at most this many. Far instances, such as distant trees covering a few
        /// pixels, then draw about this many triangles instead of a whole cluster; the LOD error still decides when.
        /// 0 = stop at the first single root.
        /// </summary>
        public int rootMinTriangles = 16;
    }
}
