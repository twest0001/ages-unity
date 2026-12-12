// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: virtual-geometry clusters as shadow casters (DESIGN section 10).
// No Unreal Engine source went into this file.
//
// The includer declares, in this order:
//   #define VG_DECLARE_SCENE_BUFFERS and include VGCommon.hlsl
//   include AgesVsmPageAccess.hlsl (or the test stub): page access and the pool
//
// Stages, each an indirect dispatch sized by the one before:
//   CullInstances  (raster view x instance)  -> chunks of 64 clusters
//   CullClusters   one group per chunk       -> visible (view, instance, cluster)
//   RasterClusters one group per cluster     -> small triangles; large ones binned per page
//   RasterTiles    one group per tile        -> one (triangle, page), 16 x 16 threads
#ifndef AGES_VSM_CLUSTER_RASTER_HLSL
#define AGES_VSM_CLUSTER_RASTER_HLSL

#include "../../Casters/Shaders/AgesVsmCasterMath.hlsl"

#define AGES_VSM_CL_CHUNK           64
#define AGES_VSM_CL_SMALL_TEXELS    32
#define AGES_VSM_CL_SUBPIXEL        256
#define AGES_VSM_CL_PAGE            128
#define AGES_VSM_CL_GUARD           4194304.0   // texels; 2^30 sub-texels still fits int
#define AGES_VSM_CL_MAX_GROUPS_X    65535u

// _AgesVsmClusterCounters word indices (AgesVsmClusterRasterizer.Counter*)
#define AGES_VSM_CL_CNT_CHUNKS          0
#define AGES_VSM_CL_CNT_PAIRS           1
#define AGES_VSM_CL_CNT_TILES           2
#define AGES_VSM_CL_CNT_TRIANGLES       3
#define AGES_VSM_CL_CNT_DROPPED_CHUNKS  4
#define AGES_VSM_CL_CNT_DROPPED_PAIRS   5
#define AGES_VSM_CL_CNT_DROPPED_TILES   6
#define AGES_VSM_CL_CNT_INSTANCES       7
#define AGES_VSM_CL_CNT_DROPPED_GUARD   8
#define AGES_VSM_CL_CNT_CLUSTERS_CULLED 9

uint _AgesVsmViewCount;
uint _AgesVsmClusterInstanceCount;
uint _AgesVsmChunkCapacity;
uint _AgesVsmPairCapacity;
uint _AgesVsmTileCapacity;
uint _AgesVsmStaticSeparate;
uint _AgesVsmArgsStage;
float _AgesVsmLodThreshold;          // shadow texels

StructuredBuffer<AgesVsmRasterView> _AgesVsmRasterViews;
StructuredBuffer<uint> _AgesVsmDynamicPrimitives;
StructuredBuffer<uint2> _AgesVsmClusterInstances;   // per VG instance: x primitive index, y 1 = casts
RWStructuredBuffer<uint4> _AgesVsmClusterChunks;    // view, instance, first cluster, count
RWStructuredBuffer<uint4> _AgesVsmClusterPairs;     // view, instance, cluster, static
RWStructuredBuffer<uint4> _AgesVsmClusterTiles;     // pair, triangle, page x | y << 16, 0
RWByteAddressBuffer _AgesVsmClusterCounters;
RWByteAddressBuffer _AgesVsmClusterArgs;
// Alpha test of VG_MATERIAL_ALPHA_CLIP materials (VG's base maps; the includer declares _VGMaterials through
// VG_DECLARE_SCENE_BUFFERS).
Texture2DArray<float4> _VGBaseMaps;
SamplerState sampler_VGBaseMaps;

uint AgesVsmClLinearGroup(uint3 groupId) { return groupId.y * AGES_VSM_CL_MAX_GROUPS_X + groupId.x; }

void AgesVsmClCount(uint word, uint value)
{
    _AgesVsmClusterCounters.InterlockedAdd(word * 4, value);
}

// ---- view setup -------------------------------------------------------------

struct AgesVsmClView
{
    AgesVsmRasterView v;
    uint  mip;
    float res;          // virtual texels across the map at this mip
    int2  lo, hi;       // texels of the uncached page rect, inclusive
    bool  isStatic;
};

bool AgesVsmClIsStatic(AgesVsmRasterView v, uint primitiveIndex)
{
    if (_AgesVsmStaticSeparate == 0u || (v.flags & AGES_VSM_VIEW_FLAG_UNCACHED) != 0u)
        return false;
    return ((_AgesVsmDynamicPrimitives[primitiveIndex >> 5] >> (primitiveIndex & 31u)) & 1u) == 0u;
}

// False when the view has nothing to raster for this slice.
bool AgesVsmClSetupView(uint viewIndex, bool isStatic, out AgesVsmClView c)
{
    c = (AgesVsmClView)0;
    c.v = _AgesVsmRasterViews[viewIndex];
    c.mip = AgesVsmViewMipLevel(c.v);
    c.res = float(uint(AGES_VSM_VIRTUAL_RESOLUTION) >> c.mip);
    c.isStatic = isStatic;
    const uint4 rect = AgesVsmUncachedPageRect(c.v.targetId, c.mip, isStatic);
    if (any(rect.xy > rect.zw))
        return false;
    c.lo = int2(rect.xy) * AGES_VSM_CL_PAGE;
    c.hi = min(int2(rect.zw + 1u) * AGES_VSM_CL_PAGE - 1, int2((int)c.res - 1, (int)c.res - 1));
    return all(c.lo <= c.hi);
}

// True when a world-space box can touch the uncached rect.
bool AgesVsmClBoxVisible(AgesVsmClView c, float3 worldCenter, float3 worldExtent)
{
    float2 lo, hi;
    if (!AgesVsmCasterBoxTexels(c.v, c.res, worldCenter, worldExtent, lo, hi))
        return false;
    return all(hi >= float2(c.lo)) && all(lo <= float2(c.hi + 1));
}

float3 AgesVsmClWorldExtent(VGInstance i, float3 e)
{
    return AgesVsmCasterWorldExtent(i.localToWorld0, i.localToWorld1, i.localToWorld2, e);
}

// Projected simplification error in shadow texels. Orthographic views have a
// constant world size per texel; perspective ones divide by the distance from
// the light to the near side of the sphere.
float AgesVsmClProjectedError(AgesVsmClView c, VGInstance inst, float4 sphere, float error)
{
    float texels = error * inst.maxScale * c.v.lodScale;
    if ((c.v.flags & AGES_VSM_VIEW_FLAG_ORTHO) == 0u)
    {
        const float3 center = AgesVsmCasterTranslate(c.v, VGTransformPoint(inst, sphere.xyz));
        texels /= max(distance(center, c.v.lightOriginOrDir.xyz) - sphere.w * inst.maxScale, 0.01);
    }
    return texels;
}

// ---- culling ----------------------------------------------------------------

[numthreads(1, 1, 1)]
void Clear()
{
    for (uint i = 0u; i < 16u; i++)
        _AgesVsmClusterCounters.Store(i * 4, 0u);
}

[numthreads(64, 1, 1)]
void CullInstances(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex)
{
    const uint index = AgesVsmClLinearGroup(groupId) * 64u + thread;
    if (index >= _AgesVsmViewCount * _AgesVsmClusterInstanceCount)
        return;
    const uint viewIndex = index / _AgesVsmClusterInstanceCount;
    const uint instanceIndex = index % _AgesVsmClusterInstanceCount;
    const uint2 info = _AgesVsmClusterInstances[instanceIndex];
    if (info.y == 0u)
        return;

    AgesVsmClView c;
    if (!AgesVsmClSetupView(viewIndex, AgesVsmClIsStatic(_AgesVsmRasterViews[viewIndex], info.x), c))
        return;
    const VGInstance inst = _VGInstances[instanceIndex];
    if (!AgesVsmClBoxVisible(c, VGTransformPoint(inst, inst.localBoundsCenter),
                             AgesVsmClWorldExtent(inst, inst.localBoundsExtents)))
        return;

    AgesVsmClCount(AGES_VSM_CL_CNT_INSTANCES, 1u);
    const uint chunks = (inst.clusterCount + AGES_VSM_CL_CHUNK - 1u) / AGES_VSM_CL_CHUNK;
    uint base;
    _AgesVsmClusterCounters.InterlockedAdd(AGES_VSM_CL_CNT_CHUNKS * 4, chunks, base);
    for (uint k = 0u; k < chunks; k++)
    {
        if (base + k >= _AgesVsmChunkCapacity)
        {
            AgesVsmClCount(AGES_VSM_CL_CNT_DROPPED_CHUNKS, chunks - k);
            break;
        }
        const uint first = k * AGES_VSM_CL_CHUNK;
        _AgesVsmClusterChunks[base + k] =
            uint4(viewIndex, instanceIndex, first, min(uint(AGES_VSM_CL_CHUNK), inst.clusterCount - first));
    }
}

[numthreads(AGES_VSM_CL_CHUNK, 1, 1)]
void CullClusters(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex)
{
    const uint chunkIndex = AgesVsmClLinearGroup(groupId);
    if (chunkIndex >= min(_AgesVsmClusterCounters.Load(AGES_VSM_CL_CNT_CHUNKS * 4), _AgesVsmChunkCapacity))
        return;
    const uint4 chunk = _AgesVsmClusterChunks[chunkIndex];
    if (thread >= chunk.w)
        return;

    const VGInstance inst = _VGInstances[chunk.y];
    const uint clusterIndex = inst.firstCluster + chunk.z + thread;
    const VGCluster cluster = _VGClusters[clusterIndex];
    const bool isStatic = AgesVsmClIsStatic(_AgesVsmRasterViews[chunk.x], _AgesVsmClusterInstances[chunk.y].x);
    AgesVsmClView c;
    if (!AgesVsmClSetupView(chunk.x, isStatic, c))
        return;

    // The cut: this level is fine enough, the next coarser one is not.
    if (!(AgesVsmClProjectedError(c, inst, cluster.lodSphere, cluster.lodError) <= _AgesVsmLodThreshold &&
          AgesVsmClProjectedError(c, inst, cluster.parentLodSphere, cluster.parentLodError) > _AgesVsmLodThreshold))
        return;
    if (!AgesVsmClBoxVisible(c, VGTransformPoint(inst, cluster.boundsCenter),
                             AgesVsmClWorldExtent(inst, cluster.boundsExtents)))
    {
        AgesVsmClCount(AGES_VSM_CL_CNT_CLUSTERS_CULLED, 1u);
        return;
    }

    uint slot;
    _AgesVsmClusterCounters.InterlockedAdd(AGES_VSM_CL_CNT_PAIRS * 4, 1u, slot);
    if (slot < _AgesVsmPairCapacity)
        _AgesVsmClusterPairs[slot] = uint4(chunk.x, chunk.y, clusterIndex, isStatic ? 1u : 0u);
    else
        AgesVsmClCount(AGES_VSM_CL_CNT_DROPPED_PAIRS, 1u);
}

// Writes the indirect arguments of the next stage from its counter.
[numthreads(1, 1, 1)]
void WriteArgs()
{
    const uint stage = _AgesVsmArgsStage;
    const uint capacity = stage == 0u ? _AgesVsmChunkCapacity
                        : stage == 1u ? _AgesVsmPairCapacity : _AgesVsmTileCapacity;
    const uint count = min(_AgesVsmClusterCounters.Load((AGES_VSM_CL_CNT_CHUNKS + stage) * 4), capacity);
    _AgesVsmClusterArgs.Store3(stage * 12, uint3(min(count, AGES_VSM_CL_MAX_GROUPS_X),
                                                 (count + AGES_VSM_CL_MAX_GROUPS_X - 1u) / AGES_VSM_CL_MAX_GROUPS_X, 1u));
}

// ---- rasterisation ----------------------------------------------------------

struct AgesVsmClVertex
{
    int2  p;        // virtual texels in 1/256ths
    float depth;
    uint  valid;
};

AgesVsmClVertex AgesVsmClTransform(AgesVsmClView c, VGInstance inst, float3 local)
{
    AgesVsmClVertex r = (AgesVsmClVertex)0;
    const float4 clip = AgesVsmTranslatedToClip(c.v, AgesVsmCasterTranslate(c.v, VGTransformPoint(inst, local)));
    if (clip.w <= 1e-6)
        return r;   // v1: no clipping against the eye plane (perspective views only)
    const float3 ndc = clip.xyz / clip.w;
    const float2 texel = float2(ndc.x * 0.5 + 0.5, 0.5 - 0.5 * ndc.y) * c.res;
    if (!all(abs(texel) < AGES_VSM_CL_GUARD))
        return r;
    r.p = (int2)round(texel * AGES_VSM_CL_SUBPIXEL);
    r.depth = ndc.z;
    r.valid = 1u;
    return r;
}

struct AgesVsmClEdge
{
    int64_t stepX, stepY;   // change of the edge function per texel
    int64_t origin;         // value at the first texel centre of the bounds, with bias
    int     bias;           // top-left rule
};

struct AgesVsmClTriangle
{
    AgesVsmClEdge e0, e1, e2;   // opposite a, b, c
    int2  first, last;          // texels whose centres are inside the bounds, clipped
    float invArea;
    float da, db, dc;           // depths
    uint  swapped;              // 1 = corners b and c were swapped to make the area positive
};

// Alpha test of one triangle: per corner (uv / w, 1 / w), so uv interpolates perspective-correct from texel
// barycentrics; dtx / dty are their changes per texel step (the sample's gradients pick the mip).
struct AgesVsmClAlpha
{
    uint   clip;
    uint   slice;
    float  cutoff;
    float3 ta, tb, tc;
    float3 dtx, dty;
};

// DXC compiles (float) of an int64_t as a conversion of its low 32 bits only, so
// the halves are converted by hand. For the non-negative values used here.
float AgesVsmClToFloat(int64_t v)
{
    return (float)(uint)(v >> 32) * 4294967296.0 + (float)(uint)v;
}

float AgesVsmClSignedToFloat(int64_t v)
{
    return v < 0 ? -AgesVsmClToFloat(-v) : AgesVsmClToFloat(v);
}

AgesVsmClEdge AgesVsmClMakeEdge(int2 from, int2 to, int2 first)
{
    AgesVsmClEdge e;
    const int64_t dx = (int64_t)to.x - from.x;
    const int64_t dy = (int64_t)to.y - from.y;
    const int64_t sx = (int64_t)first.x * AGES_VSM_CL_SUBPIXEL + AGES_VSM_CL_SUBPIXEL / 2;
    const int64_t sy = (int64_t)first.y * AGES_VSM_CL_SUBPIXEL + AGES_VSM_CL_SUBPIXEL / 2;
    e.bias = (dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1;
    e.stepX = -dy * AGES_VSM_CL_SUBPIXEL;
    e.stepY = dx * AGES_VSM_CL_SUBPIXEL;
    e.origin = dx * (sy - from.y) - dy * (sx - from.x) + e.bias;
    return e;
}

// False for triangles that cover no texel centre inside the view's rect. Both
// windings are drawn (no back-face culling).
bool AgesVsmClSetupTriangle(AgesVsmClView c, AgesVsmClVertex a, AgesVsmClVertex b, AgesVsmClVertex v,
                            out AgesVsmClTriangle t)
{
    t = (AgesVsmClTriangle)0;
    if ((a.valid & b.valid & v.valid) == 0u)
        return false;
    int64_t area = ((int64_t)b.p.x - a.p.x) * ((int64_t)v.p.y - a.p.y) -
                   ((int64_t)b.p.y - a.p.y) * ((int64_t)v.p.x - a.p.x);
    if (area == 0)
        return false;
    if (area < 0)
    {
        const AgesVsmClVertex swapped = b;
        b = v;
        v = swapped;
        area = -area;
        t.swapped = 1u;
    }
    const int2 lo = min(a.p, min(b.p, v.p));
    const int2 hi = max(a.p, max(b.p, v.p));
    t.first = max((lo + AGES_VSM_CL_SUBPIXEL / 2 - 1) >> 8, c.lo);
    t.last = min((hi - AGES_VSM_CL_SUBPIXEL / 2) >> 8, c.hi);
    if (any(t.first > t.last))
        return false;
    t.e0 = AgesVsmClMakeEdge(b.p, v.p, t.first);
    t.e1 = AgesVsmClMakeEdge(v.p, a.p, t.first);
    t.e2 = AgesVsmClMakeEdge(a.p, b.p, t.first);
    t.invArea = 1.0 / AgesVsmClToFloat(area);
    t.da = a.depth;
    t.db = b.depth;
    t.dc = v.depth;
    return true;
}

int64_t AgesVsmClEdgeAt(AgesVsmClEdge e, int2 offset)
{
    return e.origin + e.stepX * offset.x + e.stepY * offset.y;
}

// Depth at a covered texel from its edge values. z/w is affine in screen space.
float AgesVsmClDepth(AgesVsmClTriangle t, int64_t w1, int64_t w2)
{
    const float l1 = AgesVsmClToFloat(w1 - t.e1.bias) * t.invArea;
    const float l2 = AgesVsmClToFloat(w2 - t.e2.bias) * t.invArea;
    return t.da + l1 * (t.db - t.da) + l2 * (t.dc - t.da);
}

// (uv / w, 1 / w) of a cluster corner in a view; st = the material's UV scale (xy) and offset (zw).
float3 AgesVsmClAlphaCorner(AgesVsmClView c, VGInstance inst, VGVertex v, float4 st)
{
    const float4 clip = AgesVsmTranslatedToClip(c.v, AgesVsmCasterTranslate(c.v, VGTransformPoint(inst, v.position)));
    const float invW = 1.0 / max(clip.w, 1e-6);
    return float3((v.uv * st.xy + st.zw) * invW, invW);
}

// The alpha test of a set-up triangle; clip = 0 (and nothing else read) for clusters without VG_MATERIAL_ALPHA_CLIP.
AgesVsmClAlpha AgesVsmClMakeAlpha(AgesVsmClView c, VGInstance inst, VGCluster cluster, uint3 i, AgesVsmClTriangle t)
{
    AgesVsmClAlpha a = (AgesVsmClAlpha)0;
    uint slice;
    float cutoff;
    float4 st;
    if (!VGClusterAlphaClip(inst, cluster, slice, cutoff, st))
        return a;
    a.clip = 1u;
    a.slice = slice;
    a.cutoff = cutoff;
    a.ta = AgesVsmClAlphaCorner(c, inst, _VGVertices[cluster.vertexOffset + i.x], st);
    const float3 tb = AgesVsmClAlphaCorner(c, inst, _VGVertices[cluster.vertexOffset + i.y], st);
    const float3 tc = AgesVsmClAlphaCorner(c, inst, _VGVertices[cluster.vertexOffset + i.z], st);
    a.tb = t.swapped != 0u ? tc : tb;   // the triangle's corners b and c, as set up
    a.tc = t.swapped != 0u ? tb : tc;
    const float3 dab = a.tb - a.ta, dac = a.tc - a.ta;
    a.dtx = (AgesVsmClSignedToFloat(t.e1.stepX) * dab + AgesVsmClSignedToFloat(t.e2.stepX) * dac) * t.invArea;
    a.dty = (AgesVsmClSignedToFloat(t.e1.stepY) * dab + AgesVsmClSignedToFloat(t.e2.stepY) * dac) * t.invArea;
    return a;
}

// False when the texel with these edge values is cut away by the alpha test.
bool AgesVsmClAlphaKeep(AgesVsmClTriangle t, AgesVsmClAlpha a, int64_t w1, int64_t w2)
{
    const float l1 = AgesVsmClToFloat(w1 - t.e1.bias) * t.invArea;
    const float l2 = AgesVsmClToFloat(w2 - t.e2.bias) * t.invArea;
    const float3 q = a.ta + l1 * (a.tb - a.ta) + l2 * (a.tc - a.ta);
    const float2 uv = q.xy / q.z;
    const float3 qx = q + a.dtx, qy = q + a.dty;
    const float alpha = _VGBaseMaps.SampleGrad(sampler_VGBaseMaps, float3(uv, (float)a.slice),
                                               qx.xy / qx.z - uv, qy.xy / qy.z - uv).a;
    return alpha >= a.cutoff;
}

// Directional casters in front of the near plane are flattened onto it; clipped
// views drop them.
float AgesVsmClNearDepth(AgesVsmClView c, float depth)
{
    if (depth <= 1.0)
        return depth;
    return (c.v.flags & AGES_VSM_VIEW_FLAG_NEAR_CLIP) != 0u ? 0.0 : 1.0;
}

// Rasterises the texels of [lo, hi] covered by the triangle. The page table is
// read once per page touched: the mapping is the same for all of a page's texels.
void AgesVsmClRasterRegion(AgesVsmClView c, AgesVsmClTriangle t, AgesVsmClAlpha alpha, int2 lo, int2 hi)
{
    int2 page = int2(-1, -1);
    bool mapped = false;
    uint3 pageBase = uint3(0u, 0u, 0u);

    int64_t row0 = AgesVsmClEdgeAt(t.e0, lo - t.first);
    int64_t row1 = AgesVsmClEdgeAt(t.e1, lo - t.first);
    int64_t row2 = AgesVsmClEdgeAt(t.e2, lo - t.first);
    for (int y = lo.y; y <= hi.y; y++)
    {
        int64_t w0 = row0, w1 = row1, w2 = row2;
        for (int x = lo.x; x <= hi.x; x++)
        {
            bool inside = w0 >= 0 && w1 >= 0 && w2 >= 0;
            if (inside && alpha.clip != 0u)
                inside = AgesVsmClAlphaKeep(t, alpha, w1, w2);
            if (inside)
            {
                const float depth = AgesVsmClNearDepth(c, AgesVsmClDepth(t, w1, w2));

                const int2 here = int2(x, y) >> 7;
                if (any(here != page))
                {
                    page = here;
                    uint3 physical;
                    mapped = AgesVsmVirtualToPhysicalForRaster(c.v.targetId, c.mip, uint2(x, y), c.isStatic, physical);
                    pageBase = uint3(physical.xy - (uint2(x, y) & (AGES_VSM_CL_PAGE - 1u)), physical.z);
                }
                if (mapped)
                    AgesVsmWriteDepth(uint3(pageBase.xy + (uint2(x, y) & (AGES_VSM_CL_PAGE - 1u)), pageBase.z), depth);
            }
            w0 += t.e0.stepX; w1 += t.e1.stepX; w2 += t.e2.stepX;
        }
        row0 += t.e0.stepY; row1 += t.e1.stepY; row2 += t.e2.stepY;
    }
}

bool AgesVsmClEdgeMissesBox(AgesVsmClTriangle t, AgesVsmClEdge e, int2 lo, int2 hi)
{
    const int2 best = int2(e.stepX > 0 ? hi.x : lo.x, e.stepY > 0 ? hi.y : lo.y);
    return AgesVsmClEdgeAt(e, best - t.first) < 0;
}

bool AgesVsmClTriangleMissesBox(AgesVsmClTriangle t, int2 lo, int2 hi)
{
    return any(lo > hi) || AgesVsmClEdgeMissesBox(t, t.e0, lo, hi) || AgesVsmClEdgeMissesBox(t, t.e1, lo, hi) ||
           AgesVsmClEdgeMissesBox(t, t.e2, lo, hi);
}

// Large triangles are clipped to pages and binned: one tile record per mapped
// page that holds a texel centre of the triangle. Each record is drawn by a
// whole group (RasterTiles), the way a hardware draw scissored to one page would.
void AgesVsmClBinPage(AgesVsmClView c, AgesVsmClTriangle t, uint pairIndex, uint triangleIndex, int2 page)
{
    const int2 origin = page * AGES_VSM_CL_PAGE;
    const int2 lo = max(origin, t.first);
    const int2 hi = min(origin + AGES_VSM_CL_PAGE - 1, t.last);
    if (AgesVsmClTriangleMissesBox(t, lo, hi))
        return;
    uint3 physical;
    if (!AgesVsmVirtualToPhysicalForRaster(c.v.targetId, c.mip, uint2(lo), c.isStatic, physical))
        return;
    uint slot;
    _AgesVsmClusterCounters.InterlockedAdd(AGES_VSM_CL_CNT_TILES * 4, 1u, slot);
    if (slot < _AgesVsmTileCapacity)
        _AgesVsmClusterTiles[slot] = uint4(pairIndex, triangleIndex, uint(page.x) | (uint(page.y) << 16), 0u);
    else
        AgesVsmClCount(AGES_VSM_CL_CNT_DROPPED_TILES, 1u);
}

groupshared AgesVsmClVertex s_AgesVsmClVertices[VG_MAX_CLUSTER_VERTICES];
groupshared uint s_AgesVsmClLargeCount;
groupshared uint s_AgesVsmClLarge[VG_MAX_CLUSTER_TRIANGLES];    // triangle indices

bool AgesVsmClSetupClusterTriangle(AgesVsmClView c, VGCluster cluster, uint triangleIndex, out AgesVsmClTriangle t)
{
    const uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + triangleIndex]);
    return AgesVsmClSetupTriangle(c, s_AgesVsmClVertices[i.x], s_AgesVsmClVertices[i.y], s_AgesVsmClVertices[i.z], t);
}

// One group per cluster, one thread per triangle. Small triangles are drawn by
// their own thread. Large ones are collected first and binned by the whole
// group, one page per thread, so a triangle over thousands of pages does not
// keep one thread walking them in turn.
[numthreads(VG_MAX_CLUSTER_TRIANGLES, 1, 1)]
void RasterClusters(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex)
{
    const uint pairIndex = AgesVsmClLinearGroup(groupId);
    const bool live = pairIndex < min(_AgesVsmClusterCounters.Load(AGES_VSM_CL_CNT_PAIRS * 4), _AgesVsmPairCapacity);

    uint4 pair = uint4(0u, 0u, 0u, 0u);
    VGCluster cluster = (VGCluster)0;
    VGInstance inst = (VGInstance)0;
    AgesVsmClView c = (AgesVsmClView)0;
    bool ready = false;
    if (live)
    {
        pair = _AgesVsmClusterPairs[pairIndex];
        cluster = _VGClusters[pair.z];
        inst = _VGInstances[pair.y];
        ready = AgesVsmClSetupView(pair.x, pair.w != 0u, c);
    }

    if (thread == 0u)
        s_AgesVsmClLargeCount = 0u;
    if (ready && thread < VGClusterVertexCount(cluster))
        s_AgesVsmClVertices[thread] = AgesVsmClTransform(c, inst, _VGVertices[cluster.vertexOffset + thread].position);
    GroupMemoryBarrierWithGroupSync();

    const uint triangleCount = ready ? VGClusterTriangleCount(cluster) : 0u;
    if (thread == 0u && triangleCount > 0u)
        AgesVsmClCount(AGES_VSM_CL_CNT_TRIANGLES, triangleCount);

    AgesVsmClTriangle t = (AgesVsmClTriangle)0;
    bool small = false;
    if (thread < triangleCount)
    {
        const uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + thread]);
        if ((s_AgesVsmClVertices[i.x].valid & s_AgesVsmClVertices[i.y].valid & s_AgesVsmClVertices[i.z].valid) == 0u)
            AgesVsmClCount(AGES_VSM_CL_CNT_DROPPED_GUARD, 1u);
        else if (AgesVsmClSetupClusterTriangle(c, cluster, thread, t))
        {
            small = all(t.last - t.first < AGES_VSM_CL_SMALL_TEXELS);
            if (!small)
            {
                uint slot;
                InterlockedAdd(s_AgesVsmClLargeCount, 1u, slot);
                s_AgesVsmClLarge[slot] = thread;
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    const uint largeCount = s_AgesVsmClLargeCount;
    for (uint k = 0u; k < largeCount; k++)
    {
        const uint triangleIndex = s_AgesVsmClLarge[k];
        AgesVsmClTriangle large;
        if (!AgesVsmClSetupClusterTriangle(c, cluster, triangleIndex, large))
            continue;
        const int2 firstPage = large.first >> 7;
        const uint2 pages = uint2((large.last >> 7) - firstPage + 1);
        for (uint p = thread; p < pages.x * pages.y; p += VG_MAX_CLUSTER_TRIANGLES)
            AgesVsmClBinPage(c, large, pairIndex, triangleIndex, firstPage + int2(p % pages.x, p / pages.x));
    }

    if (small)
        AgesVsmClRasterRegion(c, t, AgesVsmClMakeAlpha(c, inst, cluster, VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + thread]), t),
                              t.first, t.last);
}

// One page of one large triangle. The group is a 16 x 16 block of texels that
// steps over the page's 8 x 8 blocks, so each wave writes whole rows of
// neighbouring texels; blocks the triangle misses are skipped by the whole
// group. The page is looked up once.
#define AGES_VSM_CL_TILE_BLOCK 16

[numthreads(AGES_VSM_CL_TILE_BLOCK, AGES_VSM_CL_TILE_BLOCK, 1)]
void RasterTiles(uint3 groupId : SV_GroupID, uint3 groupThread : SV_GroupThreadID)
{
    const uint tileIndex = AgesVsmClLinearGroup(groupId);
    if (tileIndex >= min(_AgesVsmClusterCounters.Load(AGES_VSM_CL_CNT_TILES * 4), _AgesVsmTileCapacity))
        return;
    const uint4 tile = _AgesVsmClusterTiles[tileIndex];
    const uint4 pair = _AgesVsmClusterPairs[tile.x];
    const VGCluster cluster = _VGClusters[pair.z];
    const VGInstance inst = _VGInstances[pair.y];
    AgesVsmClView c;
    if (!AgesVsmClSetupView(pair.x, pair.w != 0u, c))
        return;

    const uint3 i = VGUnpackTriangle(_VGTriangles[cluster.triangleOffset + tile.y]);
    AgesVsmClTriangle t;
    if (!AgesVsmClSetupTriangle(c,
            AgesVsmClTransform(c, inst, _VGVertices[cluster.vertexOffset + i.x].position),
            AgesVsmClTransform(c, inst, _VGVertices[cluster.vertexOffset + i.y].position),
            AgesVsmClTransform(c, inst, _VGVertices[cluster.vertexOffset + i.z].position), t))
        return;

    const int2 origin = int2(tile.z & 0xFFFFu, tile.z >> 16) * AGES_VSM_CL_PAGE;
    const int2 lo = max(origin, t.first);
    const int2 hi = min(origin + AGES_VSM_CL_PAGE - 1, t.last);
    if (any(lo > hi))
        return;
    uint3 physical;
    if (!AgesVsmVirtualToPhysicalForRaster(c.v.targetId, c.mip, uint2(lo), c.isStatic, physical))
        return;
    const uint2 pageBase = physical.xy - (uint2(lo) & (AGES_VSM_CL_PAGE - 1u));

    // Alpha-clipped triangles test every covered texel; others skip the test.
    const AgesVsmClAlpha alpha = AgesVsmClMakeAlpha(c, inst, cluster, i, t);

    // Edge values at this thread's texel of the first block, then stepped a
    // block at a time.
    const int2 lane = int2(groupThread.xy);
    const int2 start = origin + lane - t.first;
    int64_t row0 = AgesVsmClEdgeAt(t.e0, start);
    int64_t row1 = AgesVsmClEdgeAt(t.e1, start);
    int64_t row2 = AgesVsmClEdgeAt(t.e2, start);
    const int B = AGES_VSM_CL_TILE_BLOCK;
    for (int by = 0; by < AGES_VSM_CL_PAGE; by += B)
    {
        int64_t w0 = row0, w1 = row1, w2 = row2;
        for (int bx = 0; bx < AGES_VSM_CL_PAGE; bx += B)
        {
            const int2 block = origin + int2(bx, by);
            if (!AgesVsmClTriangleMissesBox(t, max(block, lo), min(block + B - 1, hi)))
            {
                const int2 texel = block + lane;
                if (all(texel >= lo) && all(texel <= hi) && w0 >= 0 && w1 >= 0 && w2 >= 0 &&
                    (alpha.clip == 0u || AgesVsmClAlphaKeep(t, alpha, w1, w2)))
                    AgesVsmWriteDepth(uint3(pageBase + (uint2(texel) & (AGES_VSM_CL_PAGE - 1u)), physical.z),
                                      AgesVsmClNearDepth(c, AgesVsmClDepth(t, w1, w2)));
            }
            w0 += t.e0.stepX * B; w1 += t.e1.stepX * B; w2 += t.e2.stepX * B;
        }
        row0 += t.e0.stepY * B; row1 += t.e1.stepY * B; row2 += t.e2.stepY * B;
    }
}

#endif // AGES_VSM_CLUSTER_RASTER_HLSL
