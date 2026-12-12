// P/Invoke bindings for meshoptimizer (MIT, Arseny Kapoulkine), built from Native~/meshoptimizer.
using System.Runtime.InteropServices;

namespace VirtualGeometry.EditorTools
{
    internal static unsafe class MeshOptimizerNative
    {
        const string Lib = "vgmeshopt";

        public const uint SimplifyLockBorder = 1 << 0;  // open-border vertices do not move
        public const uint SimplifyErrorAbsolute = 1 << 2;
        public const uint SimplifyPrune = 1 << 3;       // may remove small disconnected parts (within the error)
        public const uint SimplifyPermissive = 1 << 5;  // may collapse across attribute seams (meshoptimizer 1.3)
        public const byte SimplifyVertexLock = 1 << 0;
        public const byte SimplifyVertexProtect = 1 << 1; // with SimplifyPermissive: keep this vertex's attribute seam

        [StructLayout(LayoutKind.Sequential)]
        public struct Meshlet
        {
            public uint vertexOffset, triangleOffset, vertexCount, triangleCount;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct Bounds
        {
            public float centerX, centerY, centerZ, radius;
            public fixed float coneApex[3];
            public fixed float coneAxis[3];
            public float coneCutoff;
            public uint coneS8;
        }

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern void meshopt_generatePositionRemap(uint* destination, float* positions, nuint vertexCount, nuint stride);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern nuint meshopt_buildMeshletsBound(nuint indexCount, nuint maxVertices, nuint minTriangles);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern nuint meshopt_buildMeshletsSpatial(Meshlet* meshlets, uint* meshletVertices, byte* meshletTriangles,
            uint* indices, nuint indexCount, float* positions, nuint vertexCount, nuint stride,
            nuint maxVertices, nuint minTriangles, nuint maxTriangles, float fillWeight);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern nuint meshopt_simplifyWithAttributes(uint* destination, uint* indices, nuint indexCount,
            float* positions, nuint vertexCount, nuint positionStride, float* attributes, nuint attributeStride,
            float* attributeWeights, nuint attributeCount, byte* vertexLock, nuint targetIndexCount, float targetError,
            uint options, float* resultError);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern nuint meshopt_partitionClusters(uint* destination, uint* clusterIndices, nuint totalIndexCount,
            uint* clusterIndexCounts, nuint clusterCount, float* positions, nuint vertexCount, nuint stride, nuint targetPartitionSize);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern void meshopt_generateTangents(float* result, uint* indices, nuint indexCount, float* positions,
            nuint vertexCount, nuint positionStride, float* normals, nuint normalStride, float* uvs, nuint uvStride, uint options);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
        public static extern Bounds meshopt_computeSphereBounds(float* positions, nuint count, nuint positionStride, float* radii, nuint radiiStride);
    }
}
