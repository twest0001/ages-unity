// CONTRACT FILE (lead-owned). Must stay in sync with ShaderLibrary/VGCommon.hlsl.
// Change only through the lead; bump VGConstants.ContractVersion when you do.
namespace VirtualGeometry
{
    /// <summary>Shared limits, bit layouts and buffer word offsets. Mirrored 1:1 in VGCommon.hlsl.</summary>
    public static class VGConstants
    {
        public const int ContractVersion = 1;

        // ---- Cluster limits (builder must respect; raster relies on them) ----
        public const int MaxClusterTriangles = 128;   // VG_MAX_CLUSTER_TRIANGLES
        public const int MaxClusterVertices = 128;    // VG_MAX_CLUSTER_VERTICES

        // ---- Visibility buffer ID (low 32 bits of the 64-bit pixel) ----
        // bits [6:0]  triangle index inside the cluster (0..127)
        // bits [30:7] slot in the SW or HW visible-cluster list (24 bits)
        // bit  [31]   1 = slot is in the HW list, 0 = SW list
        public const int VisIdTriangleBits = 7;
        public const int VisIdSlotBits = 24;
        public const uint VisIdHardwareBit = 1u << 31;
        public const int MaxVisibleClustersLimit = 1 << VisIdSlotBits; // hard cap per list

        // ---- Dispatch ----
        public const int MaxDispatchX = 65535; // 2D dispatch: linear = groupId.y * MaxDispatchX + groupId.x

        // ---- Errors ----
        public const float InfiniteError = 3.0e38f; // parentLodError of DAG roots

        public const uint InvalidIndex = 0xFFFFFFFFu;

        // VGMaterial.flags bits
        public const uint MaterialTwoSided = 1u; // VG_MATERIAL_TWO_SIDED: both faces drawn (all rasterisers and shadows); default culls back faces
        public const uint MaterialAlphaClip = 2u; // VG_MATERIAL_ALPHA_CLIP: pixels whose base-map alpha (times baseColor.a) is below the cutoff are not drawn (all rasterisers and shadows); needs a valid baseMapSlice
        // Bits [15:8]: alpha cutoff in 1/255ths; 0 = the default cutoff (0.5). Packed into flags so the struct keeps its 32 bytes.
        public const int MaterialCutoffShift = 8;   // VG_MATERIAL_CUTOFF_SHIFT
        public const uint MaterialCutoffMask = 0xFFu << MaterialCutoffShift; // VG_MATERIAL_CUTOFF_MASK
        public const float DefaultAlphaCutoff = 0.5f;

        // VGVertex.tangentFlags bits
        public const uint VertexHasTangent = 1u;  // VG_VERTEX_HAS_TANGENT: tangentOct is valid
        public const uint VertexTangentFlip = 2u; // VG_VERTEX_TANGENT_FLIP: bitangent sign -1 (Unity tangent.w < 0)

        // ---- _VGCounters (Raw buffer of uint words) ----
        public const int CounterWordCount = 32;
        public const int CntSwTotal = 0;      // atomic append index into _VGSwClusters (both phases, cumulative)
        public const int CntHwTotal = 1;      // atomic append index into _VGHwClusters
        public const int CntSwRangeBase = 2;  // first SW slot the raster must process in the current phase
        public const int CntSwRangeCount = 3; // number of SW slots in the current phase
        public const int CntHwRangeBase = 4;
        public const int CntHwRangeCount = 5;
        public const int CntCullingPrivateFirst = 8; // words 8..31 belong to Track B

        // ---- _VGArgs (IndirectArguments | Raw, uint words). Offsets in WORDS; multiply by 4 for byte offsets. ----
        public const int ArgsWordCount = 32;
        public const int ArgsSwDispatch = 0;  // uint3: SW raster dispatch, one 128-thread group per cluster (2D, see MaxDispatchX)
        public const int HwChunkShift = 30;   // VG_HW_CHUNK_SHIFT: chunked hardware entries keep the chunk in instanceIndex bits 30-31
        public const int ArgsHwDraw = 4;      // uint4: DrawProceduralIndirect args {MaxClusterTriangles*3, hwRangeCount, 0, 0}
        public const int ArgsCullingPrivateFirst = 8; // words 8..31 belong to Track B (e.g. cluster-cull dispatch args)

        public const int DefaultMaxVisibleClusters = 1 << 20; // per list (SW and HW each)
    }

    /// <summary>Two-pass occlusion phases. Main = tested against last frame's HZB; Post = re-test of what Main rejected.</summary>
    public enum VGPhase
    {
        Main = 0,
        Post = 1,
    }
}
