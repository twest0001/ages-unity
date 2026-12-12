// CONTRACT FILE (lead-owned). GPU struct layouts; byte-identical to the HLSL structs in ShaderLibrary/VGCommon.hlsl.
//
// LAYOUT RULE (keeps D3D structured-buffer layout == Vulkan std430 layout):
//   1. Fields are only 4-byte scalars (float, uint), Vector2/float2, Vector3/float3, Vector4/float4.
//   2. A Vector3/float3 starts on a 16-byte boundary and is always followed by one 4-byte scalar.
//   3. A Vector2/float2 starts on an 8-byte boundary.
//   4. Struct size is a multiple of 16 bytes if it contains any float3/float4, else a multiple of its largest member.
//   5. No bool, half, double, matrices (use float4 rows), enums or references.
//   6. Field order in C# == field order in HLSL. Add new fields only by replacing a 'reserved' field.
//   Sizes are checked at runtime by VGLayout.Validate().
using System;
using System.Runtime.InteropServices;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>One cluster (≤128 triangles, ≤128 vertices) in the LOD DAG. 96 bytes.</summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGCluster
    {
        public Vector3 boundsCenter;    // mesh-local AABB centre (culling)
        public uint vertexOffset;       // first vertex in the vertex buffer. In VGMeshAsset: mesh-relative. On GPU: absolute (VGScene rebases).
        [Tooltip("mesh-local AABB half size")]
        public Vector3 boundsExtents;   // mesh-local AABB half size
        [Tooltip("first triangle in the triangle buffer. Mesh-relative in asset, absolute on GPU.")]
        public uint triangleOffset;     // first triangle in the triangle buffer. Mesh-relative in asset, absolute on GPU.
        public Vector4 lodSphere;       // xyz centre, w radius: bounds of the simplification step that PRODUCED this cluster (leaf: own bounds)
        public Vector4 parentLodSphere; // bounds of the simplification step that CONSUMED this cluster (root: == lodSphere)
        public float lodError;          // mesh-local error of this cluster (leaf: 0)
        public float parentLodError;    // error of the coarser clusters replacing this one (root: VGConstants.InfiniteError). Always >= lodError.
        public uint counts;             // bits 0-7 vertexCount, 8-15 triangleCount, 16-31 reserved (0)
        public uint info;               // bits 0-7 lodLevel (0 = finest), 8-15 materialSlot, 16-31 reserved (0)
        public uint groupIndex;         // id of the DAG group whose simplification produced this cluster (leaf: InvalidIndex). For streaming later.
        public uint reserved0;
        public uint reserved1;
        public uint reserved2;

        public int VertexCount => (int)(counts & 0xFF);
        public int TriangleCount => (int)((counts >> 8) & 0xFF);
        public int LodLevel => (int)(info & 0xFF);
        public int MaterialSlot => (int)((info >> 8) & 0xFF);

        public static uint PackCounts(int vertexCount, int triangleCount) => (uint)(vertexCount & 0xFF) | ((uint)(triangleCount & 0xFF) << 8);
        public static uint PackInfo(int lodLevel, int materialSlot) => (uint)(lodLevel & 0xFF) | ((uint)(materialSlot & 0xFF) << 8);
    }

    /// <summary>Uncompressed v1 vertex. 32 bytes. (Quantised format is a later optimisation; see DESIGN.md.)</summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGVertex
    {
        public Vector3 position;  // mesh-local
        public uint normalOct;    // octahedral unit normal, 2x snorm16: x in bits 0-15, y in bits 16-31 (VGPacking.EncodeOctNormal)
        public Vector2 uv;        // UV0
        public uint tangentOct;   // octahedral unit tangent (object space), encoded like normalOct; valid iff tangentFlags bit VGConstants.VertexHasTangent
        public uint tangentFlags; // VGConstants.VertexHasTangent | VGConstants.VertexTangentFlip (bitangent = -cross(n, t)); other bits 0

        public bool HasTangent => (tangentFlags & VGConstants.VertexHasTangent) != 0;

        /// <summary>Unity tangent (xyz, w = bitangent sign) or zero when the vertex has none (the resolve then derives one per triangle).</summary>
        public Vector4 Tangent
        {
            get
            {
                if (!HasTangent) return Vector4.zero;
                Vector3 t = VGPacking.DecodeOctNormal(tangentOct);
                return new Vector4(t.x, t.y, t.z, (tangentFlags & VGConstants.VertexTangentFlip) != 0 ? -1f : 1f);
            }
            set
            {
                Vector3 t = value;
                if (t.sqrMagnitude < 1e-12f) { tangentOct = 0; tangentFlags = 0; return; }
                tangentOct = VGPacking.EncodeOctNormal(t.normalized);
                tangentFlags = VGConstants.VertexHasTangent | (value.w < 0f ? VGConstants.VertexTangentFlip : 0u);
            }
        }
    }

    // Triangle buffer element: one uint per triangle = i0 | i1 << 8 | i2 << 16 (cluster-local vertex indices, bits 24-31 = 0).
    // Vertex buffer index = cluster.vertexOffset + localIndex. Triangle buffer index = cluster.triangleOffset + t.

    /// <summary>One placed instance. 144 bytes.</summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGInstance
    {
        [Tooltip("rows of the 3x4 affine matrix")]
        public Vector4 localToWorld0; // rows of the 3x4 affine matrix
        public Vector4 localToWorld1;
        public Vector4 localToWorld2;
        [Tooltip("rows of the inverse 3x4 affine matrix")]
        public Vector4 worldToLocal0; // rows of the inverse 3x4 affine matrix
        public Vector4 worldToLocal1;
        public Vector4 worldToLocal2;
        [Tooltip("mesh-local AABB of the whole mesh")]
        public Vector3 localBoundsCenter;  // mesh-local AABB of the whole mesh
        [Tooltip("absolute index of the mesh's first cluster in _VGClusters")]
        public uint firstCluster;          // absolute index of the mesh's first cluster in _VGClusters
        public Vector3 localBoundsExtents;
        [Tooltip("all clusters of the mesh, every LOD level")]
        public uint clusterCount;          // all clusters of the mesh, every LOD level
        public float maxScale;             // max axis scale of localToWorld (scales errors and sphere radii)
        [Tooltip("index into _VGMaterials; material = materialBase + cluster.materialSlot")]
        public uint materialBase;          // index into _VGMaterials; material = materialBase + cluster.materialSlot
        public uint meshIndex;             // VGScene mesh index (debug)
        public uint flags;                 // reserved (0)
    }

    /// <summary>
    /// Surface parameters for the rasterisers and the resolve (URP Lit-like). 80 bytes. Textures are slices of the
    /// resolve's texture arrays (VGGpuRaster.BaseMaps / NormalMaps / MaskMaps); InvalidIndex = none. Start from
    /// <see cref="Default"/> (or <see cref="FromUrpLit"/>): a zeroed struct has slice 0 everywhere.
    /// </summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGMaterial
    {
        [Tooltip("linear RGBA; alpha multiplies the base map alpha for the alpha test")]
        public Vector4 baseColor;      // linear RGBA; alpha multiplies the base map alpha for the alpha test
        public float metallic;         // used when there is no mask map (with one: mask R, as URP Lit with a metallic map)
        [Tooltip("multiplies mask A when there is a mask map")]
        public float smoothness;       // multiplies mask A when there is a mask map
        public uint baseMapSlice;      // slice in VGGpuRaster.BaseMaps (sRGB albedo, alpha = coverage), InvalidIndex = none
        public uint flags;             // VGConstants.MaterialTwoSided | MaterialAlphaClip, bits [15:8] alpha cutoff; other bits reserved (0)
        public Vector4 uvScaleOffset;  // xy scale, zw offset applied to UV0 for every map (URP _BaseMap_ST); scale (0,0) is read as (1,1)
        public uint normalMapSlice;    // slice in VGGpuRaster.NormalMaps (tangent space, Unity normal-map encoding), InvalidIndex = none
        public uint maskMapSlice;      // slice in VGGpuRaster.MaskMaps (linear: R metallic, G occlusion, A smoothness), InvalidIndex = none
        [Tooltip("URP _BumpScale")]
        public float normalScale;      // URP _BumpScale
        public float occlusionStrength;// URP _OcclusionStrength (mask G)
        public uint reserved0;
        public uint reserved1;
        public uint reserved2;
        public uint reserved3;

        public bool TwoSided
        {
            get => (flags & VGConstants.MaterialTwoSided) != 0;
            set => flags = value ? flags | VGConstants.MaterialTwoSided : flags & ~VGConstants.MaterialTwoSided;
        }

        /// <summary>Alpha-masked: pixels whose base-map alpha times baseColor.a is below <see cref="AlphaCutoff"/> are not drawn. Needs a valid baseMapSlice.</summary>
        public bool AlphaClip
        {
            get => (flags & VGConstants.MaterialAlphaClip) != 0;
            set => flags = value ? flags | VGConstants.MaterialAlphaClip : flags & ~VGConstants.MaterialAlphaClip;
        }

        /// <summary>Cutoff of <see cref="AlphaClip"/>, stored in 1/255ths in flags bits [15:8] (0 there = the default 0.5).</summary>
        public float AlphaCutoff
        {
            get
            {
                uint b = (flags & VGConstants.MaterialCutoffMask) >> VGConstants.MaterialCutoffShift;
                return b == 0 ? VGConstants.DefaultAlphaCutoff : b / 255f;
            }
            set
            {
                uint b = (uint)Mathf.Clamp(Mathf.RoundToInt(value * 255f), 1, 255);
                flags = (flags & ~VGConstants.MaterialCutoffMask) | (b << VGConstants.MaterialCutoffShift);
            }
        }

        /// <summary>Converts an inspector (sRGB) colour the way URP does for _BaseColor: to linear in Linear colour space, unchanged in Gamma.</summary>
        public static Vector4 ShaderColor(Color c) => QualitySettings.activeColorSpace == ColorSpace.Linear ? c.linear : c;

        public static VGMaterial Default => new VGMaterial
        {
            baseColor = new Vector4(0.8f, 0.8f, 0.8f, 1f), metallic = 0f, smoothness = 0.5f,
            baseMapSlice = VGConstants.InvalidIndex, flags = 0,
            uvScaleOffset = new Vector4(1f, 1f, 0f, 0f),
            normalMapSlice = VGConstants.InvalidIndex, maskMapSlice = VGConstants.InvalidIndex,
            normalScale = 1f, occlusionStrength = 1f,
        };

        /// <summary>
        /// The VG material that matches a URP Lit (or Simple Lit / Complex Lit) material: colour, metallic, smoothness,
        /// tiling, normal scale, occlusion strength, alpha clip and cutoff, render face. Texture slices are the caller's
        /// (pass InvalidIndex for none): the mask map is the metallic map with occlusion in G (URP reads metallic from R,
        /// occlusion from G and smoothness from A). The alpha test needs a base map (no base map = nothing clipped).
        /// </summary>
        public static VGMaterial FromUrpLit(Material m, uint baseMapSlice = VGConstants.InvalidIndex,
            uint normalMapSlice = VGConstants.InvalidIndex, uint maskMapSlice = VGConstants.InvalidIndex)
        {
            var v = Default;
            v.baseMapSlice = baseMapSlice; v.normalMapSlice = normalMapSlice; v.maskMapSlice = maskMapSlice;
            if (m == null) return v;
            if (m.HasProperty("_BaseColor")) v.baseColor = ShaderColor(m.GetColor("_BaseColor"));
            if (m.HasProperty("_Metallic")) v.metallic = m.GetFloat("_Metallic");
            if (m.HasProperty("_Smoothness")) v.smoothness = m.GetFloat("_Smoothness");
            if (m.HasProperty("_BaseMap")) { Vector2 s = m.GetTextureScale("_BaseMap"), o = m.GetTextureOffset("_BaseMap"); v.uvScaleOffset = new Vector4(s.x, s.y, o.x, o.y); }
            if (m.HasProperty("_BumpScale")) v.normalScale = m.GetFloat("_BumpScale");
            if (m.HasProperty("_OcclusionStrength")) v.occlusionStrength = m.GetFloat("_OcclusionStrength");
            v.AlphaClip = m.HasProperty("_AlphaClip") ? m.GetFloat("_AlphaClip") > 0.5f : m.IsKeywordEnabled("_ALPHATEST_ON");
            if (v.AlphaClip && m.HasProperty("_Cutoff")) v.AlphaCutoff = m.GetFloat("_Cutoff");
            v.TwoSided = m.HasProperty("_Cull") && Mathf.RoundToInt(m.GetFloat("_Cull")) == (int)UnityEngine.Rendering.CullMode.Off;
            return v;
        }
    }

    /// <summary>Entry of _VGSwClusters / _VGHwClusters. 8 bytes.</summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGVisibleCluster
    {
        [Tooltip("index into _VGInstances")]
        public uint instanceIndex; // index into _VGInstances
        [Tooltip("absolute index into _VGClusters")]
        public uint clusterIndex;  // absolute index into _VGClusters
    }

    /// <summary>Per-mesh culling data in _VGMeshInfo, indexed by VGInstance.meshIndex. 16 bytes.</summary>
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public struct VGMeshInfo
    {
        /// <summary>Mesh-local: largest |sphere centre - bounds centre| + radius over every cluster's lod and parent
        /// sphere. Every LOD-rule sphere of an instance lies within lodReach * maxScale of its bounds centre.</summary>
        [Tooltip("Mesh-local: largest |sphere center - bounds center| + radius over every cluster's lod and parent sphere. Every LOD-rule sphere of an instance lies within lodReach * maxScale of its bounds center.")]
        public float lodReach;
        public uint flags;      // VGMeshInfo.SortedByParentError: clusters ascend by parentLodError (lets the culler skip a prefix)
        public uint reserved0;
        public uint reserved1;

        public const uint SortedByParentError = 1u;
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGLayout
    {
        public const int ClusterStride = 96;
        public const int VertexStride = 32;
        public const int TriangleStride = 4;
        public const int InstanceStride = 144;
        public const int MaterialStride = 80;
        public const int VisibleClusterStride = 8;
        public const int MeshInfoStride = 16;
        public const int VisBufferBytesPerPixel = 8;

        static bool s_Validated;

        /// <summary>Throws if a C# struct drifted from the documented size.</summary>
        public static void Validate()
        {
            if (s_Validated) return;
            Check<VGCluster>(ClusterStride);
            Check<VGVertex>(VertexStride);
            Check<VGInstance>(InstanceStride);
            Check<VGMaterial>(MaterialStride);
            Check<VGVisibleCluster>(VisibleClusterStride);
            Check<VGMeshInfo>(MeshInfoStride);
            s_Validated = true;
        }

        static void Check<T>(int expected) where T : struct
        {
            int size = UnsafeUtility.SizeOf<T>();
            if (size != expected)
                throw new InvalidOperationException($"VirtualGeometry layout drift: {typeof(T).Name} is {size} bytes, contract says {expected}.");
        }
    }
}
