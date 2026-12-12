// CONTRACT FILE (lead-owned). Byte-identical mirror of Runtime/Contracts/VGLayout.cs + VGConstants.cs.
// Layout rule: see VGLayout.cs header. Include path:
//   #include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGCommon.hlsl"
#ifndef VG_COMMON_INCLUDED
#define VG_COMMON_INCLUDED

#define VG_CONTRACT_VERSION        1
#define VG_MAX_CLUSTER_TRIANGLES   128
#define VG_MAX_CLUSTER_VERTICES    128
#define VG_VISID_TRIANGLE_BITS     7
#define VG_VISID_SLOT_BITS         24
#define VG_VISID_HW_BIT            0x80000000u
#define VG_MAX_DISPATCH_X          65535
#define VG_INFINITE_ERROR          3.0e38
#define VG_INVALID_INDEX           0xFFFFFFFFu
#define VG_MATERIAL_TWO_SIDED      1u  // VGMaterial.flags bit (VGConstants.MaterialTwoSided)
#define VG_MATERIAL_ALPHA_CLIP     2u  // VGMaterial.flags bit (VGConstants.MaterialAlphaClip)
#define VG_MATERIAL_CUTOFF_SHIFT   8   // flags bits [15:8]: alpha cutoff in 1/255ths, 0 = 0.5 (VGConstants.MaterialCutoffShift)
#define VG_MATERIAL_CUTOFF_MASK    0xFF00u
#define VG_VERTEX_HAS_TANGENT      1u  // VGVertex.tangentFlags bit (VGConstants.VertexHasTangent)
#define VG_VERTEX_TANGENT_FLIP     2u  // VGVertex.tangentFlags bit (VGConstants.VertexTangentFlip)

// _VGCounters word indices (byte offset = index * 4)
#define VG_CNT_SW_TOTAL            0
#define VG_CNT_HW_TOTAL            1
#define VG_CNT_SW_RANGE_BASE       2
#define VG_CNT_SW_RANGE_COUNT      3
#define VG_CNT_HW_RANGE_BASE       4
#define VG_CNT_HW_RANGE_COUNT      5
#define VG_CNT_CULLING_PRIVATE     8   // 8..31: Track B

// _VGArgs word indices (byte offset = index * 4)
#define VG_ARGS_SW_DISPATCH        0   // uint3
#define VG_ARGS_HW_DRAW            4   // uint4 {VG_MAX_CLUSTER_TRIANGLES*3 (chunked views: chunk*3), hwRangeCount, 0, 0}
#define VG_HW_CHUNK_SHIFT          30u // chunked HW entries (shadow views): instanceIndex bits 30-31 = chunk of the cluster
#define VG_ARGS_CULLING_PRIVATE    8   // 8..31: Track B

struct VGCluster            // 96 bytes
{
    float3 boundsCenter;    uint vertexOffset;
    float3 boundsExtents;   uint triangleOffset;
    float4 lodSphere;
    float4 parentLodSphere;
    float  lodError;        float parentLodError;   uint counts;    uint info;
    uint   groupIndex;      uint reserved0;         uint reserved1; uint reserved2;
};

struct VGVertex             // 32 bytes
{
    float3 position;        uint normalOct;
    float2 uv;              uint tangentOct;        uint tangentFlags;
};

struct VGInstance           // 144 bytes
{
    float4 localToWorld0;
    float4 localToWorld1;
    float4 localToWorld2;
    float4 worldToLocal0;
    float4 worldToLocal1;
    float4 worldToLocal2;
    float3 localBoundsCenter;   uint firstCluster;
    float3 localBoundsExtents;  uint clusterCount;
    float  maxScale;            uint materialBase;  uint meshIndex; uint flags;
};

struct VGMaterial           // 80 bytes
{
    float4 baseColor;
    float  metallic;        float smoothness;       uint baseMapSlice;  uint flags;
    float4 uvScaleOffset;
    uint   normalMapSlice;  uint maskMapSlice;      float normalScale;  float occlusionStrength;
    uint   reserved0;       uint reserved1;         uint reserved2;     uint reserved3;
};

struct VGVisibleCluster     // 8 bytes
{
    uint instanceIndex;
    uint clusterIndex;
};

struct VGMeshInfo           // 16 bytes, _VGMeshInfo[VGInstance.meshIndex] (culling)
{
    float lodReach;         uint flags;             uint reserved0;     uint reserved1;
};
#define VG_MESH_SORTED_BY_PARENT_ERROR 1u

// Alpha cutoff of a material's flags (VGMaterial.AlphaCutoff).
float VGMaterialAlphaCutoff(uint flags)
{
    uint b = (flags & VG_MATERIAL_CUTOFF_MASK) >> VG_MATERIAL_CUTOFF_SHIFT;
    return b == 0u ? 0.5 : (float)b * (1.0 / 255.0);
}

// ---- Constants (set per pass; see VGShaderIds.cs) ----
float4x4 _VGViewProj;
float4x4 _VGPrevViewProj;
float4   _VGCameraPosWS;    // xyz pos, w near
float4   _VGViewport;       // w, h, 1/w, 1/h
float4   _VGLodParams;      // x lodScale, y thresholdPx, z swMaxExtentPx, w frameIndex
float4   _VGSceneCounts;    // exact integers as float: x instances, y clusters, z maxVisibleClusters, w historyValid (use (uint)_VGSceneCounts.x)

// Read-only scene buffers. A shader that needs them: #define VG_DECLARE_SCENE_BUFFERS before including, or declare yourself.
#ifdef VG_DECLARE_SCENE_BUFFERS
StructuredBuffer<VGCluster>  _VGClusters;
StructuredBuffer<VGVertex>   _VGVertices;
StructuredBuffer<uint>       _VGTriangles;
StructuredBuffer<VGInstance> _VGInstances;
StructuredBuffer<VGMaterial> _VGMaterials;
#endif

// ---- Cluster field accessors ----
uint VGClusterVertexCount(VGCluster c)   { return c.counts & 0xFFu; }
uint VGClusterTriangleCount(VGCluster c) { return (c.counts >> 8) & 0xFFu; }
uint VGClusterLodLevel(VGCluster c)      { return c.info & 0xFFu; }
uint VGClusterMaterialSlot(VGCluster c)  { return (c.info >> 8) & 0xFFu; }

uint3 VGUnpackTriangle(uint t) { return uint3(t & 0xFFu, (t >> 8) & 0xFFu, (t >> 16) & 0xFFu); }

float3 VGDecodeOctNormal(uint p)
{
    float2 e = float2((float)(int)(p << 16) / (32767.0 * 65536.0), (float)(int)(p & 0xFFFF0000u) / (32767.0 * 65536.0));
    e = max(e, -1.0);
    float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
    float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

// ---- Materials ----
// UV0 -> map UV (URP _BaseMap_ST). A zero scale (zeroed struct) is read as 1.
float4 VGMaterialUVScaleOffset(VGMaterial m)
{
    return float4(any(m.uvScaleOffset.xy != 0.0) ? m.uvScaleOffset.xy : float2(1.0, 1.0), m.uvScaleOffset.zw);
}
float2 VGMaterialUV(VGMaterial m, float2 uv)
{
    float4 st = VGMaterialUVScaleOffset(m);
    return uv * st.xy + st.zw;
}

// Object-space tangent (xyz) and bitangent sign (w) of a triangle, from its positions and UVs (the per-triangle
// fallback when the vertices carry none). Zero xyz for a degenerate UV mapping.
float4 VGTriangleTangent(float3 p0, float3 p1, float3 p2, float2 t0, float2 t1, float2 t2)
{
    float3 e1 = p1 - p0, e2 = p2 - p0;
    float2 d1 = t1 - t0, d2 = t2 - t0;
    float det = d1.x * d2.y - d2.x * d1.y;
    if (abs(det) < 1e-20) return float4(0.0, 0.0, 0.0, 1.0);
    float r = 1.0 / det;
    float3 t = (e1 * d2.y - e2 * d1.y) * r;
    float3 b = (e2 * d1.x - e1 * d2.x) * r;
    float3 n = cross(e1, e2);
    return float4(t, dot(cross(n, t), b) < 0.0 ? -1.0 : 1.0);
}

float4 VGVertexTangent(VGVertex v)
{
    return float4(VGDecodeOctNormal(v.tangentOct), (v.tangentFlags & VG_VERTEX_TANGENT_FLIP) != 0u ? -1.0 : 1.0);
}
bool VGVertexHasTangent(VGVertex v) { return (v.tangentFlags & VG_VERTEX_HAS_TANGENT) != 0u; }

// ---- Transforms ----
float3 VGTransformPoint(VGInstance i, float3 p)
{
    float4 q = float4(p, 1.0);
    return float3(dot(i.localToWorld0, q), dot(i.localToWorld1, q), dot(i.localToWorld2, q));
}
float3 VGTransformDirection(VGInstance i, float3 d)
{
    return float3(dot(i.localToWorld0.xyz, d), dot(i.localToWorld1.xyz, d), dot(i.localToWorld2.xyz, d));
}
// Normal = inverse-transpose: n_ws = n.x*W0 + n.y*W1 + n.z*W2 (W = worldToLocal rows)
float3 VGTransformNormal(VGInstance i, float3 n)
{
    return normalize(n.x * i.worldToLocal0.xyz + n.y * i.worldToLocal1.xyz + n.z * i.worldToLocal2.xyz);
}

// A mirroring transform (negative determinant) reverses the winding of every triangle.
bool VGInstanceMirrored(VGInstance i)
{
    return dot(i.localToWorld0.xyz, cross(i.localToWorld1.xyz, i.localToWorld2.xyz)) < 0.0;
}

// Back-face rule shared by every rasteriser. frontSign: the sign of the y-down pixel-space area of a front face
// under this projection (_VGFrontSign). A triangle faces the viewer iff det(xyw of its three clip positions) * frontSign < 0;
// the homogeneous form stays right for triangles that cross the near plane.
bool VGClipBackFacing(float4 a, float4 b, float4 c, float frontSign)
{
    return determinant(float3x3(a.xyw, b.xyw, c.xyw)) * frontSign >= 0.0;
}

#ifdef VG_DECLARE_SCENE_BUFFERS
bool VGClusterTwoSided(VGInstance i, VGCluster c)
{
    return (_VGMaterials[i.materialBase + VGClusterMaterialSlot(c)].flags & VG_MATERIAL_TWO_SIDED) != 0;
}

// Alpha test of a cluster's material: false when it has no alpha clip (or no base map); otherwise the base-map slice and
// the cutoff divided by baseColor.a (so the test is texture alpha < cutoff, the same as baseColor.a * alpha < cutoff).
bool VGClusterAlphaClip(VGInstance i, VGCluster c, out uint slice, out float cutoff)
{
    VGMaterial m = _VGMaterials[i.materialBase + VGClusterMaterialSlot(c)];
    slice = m.baseMapSlice;
    cutoff = VGMaterialAlphaCutoff(m.flags) / max(m.baseColor.a, 1e-4);
    return (m.flags & VG_MATERIAL_ALPHA_CLIP) != 0u && m.baseMapSlice != VG_INVALID_INDEX;
}

// VGClusterAlphaClip plus the material's UV transform (VGMaterialUVScaleOffset): sample at uv * st.xy + st.zw.
bool VGClusterAlphaClip(VGInstance i, VGCluster c, out uint slice, out float cutoff, out float4 st)
{
    st = VGMaterialUVScaleOffset(_VGMaterials[i.materialBase + VGClusterMaterialSlot(c)]);
    return VGClusterAlphaClip(i, c, slice, cutoff);
}

// For a pass that draws with hardware Cull Back (VGRasterHW, VGShadowCaster): which triangle corner this vertex
// invocation emits. Corners 1 and 2 swap (reversing the winding) for a mirrored instance of a one-sided material, and
// for a back face of a two-sided material, so the hardware keeps exactly what VGRasterSW keeps. All three invocations of
// a triangle evaluate the same expression on the same inputs, so they agree. Only two-sided materials pay for the
// three-vertex test.
uint VGFacingCorner(VGInstance inst, VGCluster c, uint3 tri, uint corner, float4x4 viewProj, float frontSign)
{
    bool reverse;
    if (VGClusterTwoSided(inst, c))
    {
        float4 p0 = mul(viewProj, float4(VGTransformPoint(inst, _VGVertices[c.vertexOffset + tri.x].position), 1.0));
        float4 p1 = mul(viewProj, float4(VGTransformPoint(inst, _VGVertices[c.vertexOffset + tri.y].position), 1.0));
        float4 p2 = mul(viewProj, float4(VGTransformPoint(inst, _VGVertices[c.vertexOffset + tri.z].position), 1.0));
        reverse = VGClipBackFacing(p0, p1, p2, frontSign);
    }
    else reverse = VGInstanceMirrored(inst);
    return reverse ? (3u - corner) % 3u : corner;
}
#endif

// NDC (after divide) -> pixel coordinates matching SV_Position in the vis buffer (y down).
float2 VGNdcToPixel(float2 ndc) { return (ndc * float2(0.5, -0.5) + 0.5) * _VGViewport.xy; }

// ---- LOD cut (identical to VGLodMath.cs) ----
float VGProjectedErrorPx(float3 centerWS, float radiusWS, float errorWS)
{
    float d = max(distance(centerWS, _VGCameraPosWS.xyz) - radiusWS, _VGCameraPosWS.w);
    return errorWS * _VGLodParams.x / d;
}
// thresholdPx: _VGLodParams.y, or a coarser value (the culler raises it while a visible-cluster list is full).
bool VGIsClusterSelectedAt(VGCluster c, VGInstance inst, float thresholdPx)
{
    float s = inst.maxScale;
    float self   = VGProjectedErrorPx(VGTransformPoint(inst, c.lodSphere.xyz),       c.lodSphere.w * s,       c.lodError * s);
    float parent = VGProjectedErrorPx(VGTransformPoint(inst, c.parentLodSphere.xyz), c.parentLodSphere.w * s, c.parentLodError * s);
    return self <= thresholdPx && parent > thresholdPx;
}
bool VGIsClusterSelected(VGCluster c, VGInstance inst) { return VGIsClusterSelectedAt(c, inst, _VGLodParams.y); }

// ---- Dispatch helpers ----
// A 1D count of groups as a 2D dispatch: x = min(groups, VG_MAX_DISPATCH_X), y = ceil(groups / VG_MAX_DISPATCH_X).
uint VGLinearGroupId(uint3 groupId) { return groupId.y * VG_MAX_DISPATCH_X + groupId.x; }
uint3 VGDispatchArgs2D(uint groups)
{
    uint y = min((groups + VG_MAX_DISPATCH_X - 1u) / VG_MAX_DISPATCH_X, (uint)VG_MAX_DISPATCH_X);
    return uint3(min(groups, (uint)VG_MAX_DISPATCH_X), y, groups == 0u ? 0u : 1u);
}

#include "Packages/com.twest.virtualgeometry/Runtime/ShaderLibrary/VGVisBuffer.hlsl"

#endif // VG_COMMON_INCLUDED
