// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code, contains no Unreal Engine source).
// GPU twins of the records defined in native/systems/vsm/include/ages/ages_vsm.h, the
// resource names every kernel binds, and the page-access entry points that the
// ported kernels (Track B) provide to the caster rasterisers (Track D).
//
// Engine-neutral: no Unity macros. A pass adapter defines AGES_VSM_* binding
// macros before including this (see docs/systems/vsm/DESIGN.md section 6).
//
// Layout rule (same as VG's): 4-byte scalars only, rows of 16 bytes, struct
// size a multiple of 16. Matrices are stored as rows: p'.i = dot(row[i], p).
#ifndef AGES_VSM_GPU_HLSL
#define AGES_VSM_GPU_HLSL

// Must equal AGES_VSM_GPU_FORMAT in ages_vsm.h. Bump both together.
#define AGES_VSM_GPU_FORMAT 1

#define AGES_VSM_PAGE_SIZE              128
#define AGES_VSM_LEVEL0_DIM_PAGES       128
#define AGES_VSM_MAX_MIP_LEVELS         8
#define AGES_VSM_VIRTUAL_RESOLUTION     16384
#define AGES_VSM_MAX_SINGLE_PAGE_MAPS   8192
#define AGES_VSM_RASTER_WINDOW_PAGES    4
#define AGES_VSM_PROJECTION_RECORD_SIZE 368
#define AGES_VSM_FRAME_CONSTANT_WORDS   128
#define AGES_VSM_INVALIDATION_BATCH     64

// ---- ages_vsm_next_data (16 B), indexed by last frame's vsm id -------------
#define AGES_VSM_NEXT_KEEP_PAGE 1u
#define AGES_VSM_NEXT_ID_VALID  2u
struct AgesVsmNextData
{
    uint  flags;
    int   nextId;
    int2  pageOffset;          // clipmap pan in pages
};

// ---- ages_vsm_raster_view (208 B) -----------------------------------------
#define AGES_VSM_VIEW_FLAG_UNCACHED        1u
#define AGES_VSM_VIEW_FLAG_RECEIVER_MASK   2u
#define AGES_VSM_VIEW_FLAG_HZB_TEST        4u
#define AGES_VSM_VIEW_FLAG_ORTHO           8u
#define AGES_VSM_VIEW_FLAG_NEAR_CLIP       16u
#define AGES_VSM_VIEW_FLAG_DISTANCE_CULL   32u
#define AGES_VSM_VIEW_FLAG_MIN_RADIUS_CULL 64u
struct AgesVsmRasterView
{
    float4 translatedWorldToClip[4];      // rows
    float4 prevTranslatedWorldToClip[4];  // rows, rebased to this frame's translation
    float3 preViewTranslationHigh;
    int    targetId;                      // vsm id this view renders into
    float3 preViewTranslationLow;
    uint   mipLevelAndCount;              // mip | (count << 8)
    float  lodScale;
    float  rangeCullDistance;
    float  dynamicDepthCullMin;           // reversed-Z
    float  dynamicDepthCullMax;
    uint   flags;                         // AGES_VSM_VIEW_FLAG_*
    uint   lightingChannelMask;
    int    prevTargetId;                  // -1 = none
    float  minScreenRadius;
    float4 lightOriginOrDir;              // w = 1 position (translated), w = 0 direction
};

uint AgesVsmViewMipLevel(AgesVsmRasterView v) { return v.mipLevelAndCount & 0xFFu; }
uint AgesVsmViewMipCount(AgesVsmRasterView v) { return v.mipLevelAndCount >> 8; }

// World position (double split as high + low floats) to the view's clip space.
float4 AgesVsmTranslatedToClip(AgesVsmRasterView v, float3 translatedWorld)
{
    float4 p = float4(translatedWorld, 1.0);
    return float4(dot(v.translatedWorldToClip[0], p), dot(v.translatedWorldToClip[1], p),
                  dot(v.translatedWorldToClip[2], p), dot(v.translatedWorldToClip[3], p));
}

// ---- ages_vsm_gpu_instance (96 B), host-filled ------------------------------
#define AGES_VSM_INSTANCE_VALID       1u
#define AGES_VSM_INSTANCE_CAST_SHADOW 2u
#define AGES_VSM_INSTANCE_CLUSTERED   4u
#define AGES_VSM_INSTANCE_HIDDEN      8u
struct AgesVsmGpuInstance
{
    float4 localToWorld[3];      // rows of the 3x4 affine, world space (not translated)
    float3 localBoundsCenter;
    uint   primitiveIndex;       // owning caster's handle index (dynamic-primitive bit index)
    float3 localBoundsExtent;
    uint   flags;                // AGES_VSM_INSTANCE_*
    uint4  user;                 // binding-defined; clustered: x = VG instance index
};

float3 AgesVsmInstanceToWorld(AgesVsmGpuInstance i, float3 local)
{
    float4 p = float4(local, 1.0);
    return float3(dot(i.localToWorld[0], p), dot(i.localToWorld[1], p), dot(i.localToWorld[2], p));
}

// ---- ages_vsm_invalidation_item (16 B) --------------------------------------
#define AGES_VSM_INVALIDATION_FORCE_STATIC 1u
struct AgesVsmInvalidationItem
{
    uint firstInstance;
    uint instanceCount;          // <= AGES_VSM_INVALIDATION_BATCH
    uint payload;                // (vsmId << 8) | AGES_VSM_INVALIDATION_*
    uint pad0;
};

// ---- resource names (bound by the pass adapter; Unity: AgesVsmShaderIds) ----
//  _AgesVsmConstants          cbuffer, AGES_VSM_FRAME_CONSTANT_WORDS uint words (layout: EpicDerived kernels)
//  _AgesVsmPhysicalPool       RWTexture2DArray<uint>  depth as asuint(deviceZ), reversed-Z; slice 0 dynamic, 1 static
//  _AgesVsmPageTable          Texture2D<uint>         page table (all mips packed; layout: EpicDerived)
//  _AgesVsmPageFlags          Texture2D<uint>         hierarchical page flags
//  _AgesVsmPageRequestFlags   RWTexture2D<uint>       marking output
//  _AgesVsmProjection         ByteAddressBuffer       AGES_VSM_PROJECTION_RECORD_SIZE bytes per vsm id
//  _AgesVsmNextData           StructuredBuffer<AgesVsmNextData>
//  _AgesVsmRasterViews        StructuredBuffer<AgesVsmRasterView>
//  _AgesVsmInstances          StructuredBuffer<AgesVsmGpuInstance>
//  _AgesVsmInvalidationItems  StructuredBuffer<AgesVsmInvalidationItem>
//  _AgesVsmDynamicPrimitives  StructuredBuffer<uint> bitset by primitiveIndex
//  _AgesVsmUncachedPageRects  StructuredBuffer<uint4>  per (vsm id, mip): page rect needing raster
//  _AgesVsmAllocatedPageRects StructuredBuffer<uint4>  per (vsm id, mip): any allocated page
//  _AgesVsmHzb                Texture2DArray<float>    per-page HZB (optional)
//  _AgesVsmScreenShadow       RWTexture2D<float>       projection output for the main light

// ---- page access: implemented by Track B ----------------------------------
// Track B ports the page-table encoding into Shaders/EpicDerived/ and exposes
// it through Shaders/AgesVsmPageAccess.hlsl (our wrapper) which defines
//
//   // True if the texel of map `vsmId` at `mip` must be rasterised this frame
//   // (allocated, valid for rendering, and in an uncached page for the chosen
//   // dynamic/static slice). physicalTexel.z is the pool slice.
//   bool AgesVsmVirtualToPhysicalForRaster(int vsmId, uint mip, uint2 virtualTexel,
//                                          bool isStaticCaster, out uint3 physicalTexel);
//
//   // Uncached page rect (min.xy, max.xy inclusive, in pages) of a map at a mip.
//   uint4 AgesVsmUncachedPageRect(int vsmId, uint mip, bool isStaticCaster);
//
//   // Depth write: the kernels use 32-bit InterlockedMax on asuint(deviceZ).
//   void AgesVsmWriteDepth(uint3 physicalTexel, float deviceZ);
//
// Track D codes against these names only. Until B lands, D uses
// Shaders/Tests/AgesVsmPageAccessStub.hlsl (identity mapping, one map).

#endif // AGES_VSM_GPU_HLSL
