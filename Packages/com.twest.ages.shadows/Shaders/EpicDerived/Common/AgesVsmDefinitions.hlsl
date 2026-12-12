// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_VSM_DEFINITIONS_HLSL
#define AGES_VSM_DEFINITIONS_HLSL

// Page size, level 0 size, mip count, single-page map count and record sizes come
// from the contract header.
#include "../../Contract/AgesVsmGpu.hlsl"

#define AGES_VSM_LOG2_PAGE_SIZE 7u
#define AGES_VSM_PAGE_SIZE_MASK 127u
#define AGES_VSM_LOG2_LEVEL0_DIM_PAGES 7u

// One page-table entry is reserved for all the single-page maps (one entry holds
// 128 x 128 slots, which is more than the single-page map limit).
#define AGES_VSM_LOG2_FULL_SHADOW_MAP_OFFSET 0u
#define AGES_VSM_PAGE_TABLE_FULL_SHADOW_MAP_OFFSET 1u
#define AGES_VSM_LOG2_SINGLE_PAGE_REGION_WIDTH 7u
#define AGES_VSM_LOG2_SINGLE_PAGE_REGION_MASK 127u
#define AGES_VSM_SINGLE_PAGE_REGION_WIDTH 128u

// Maximum number of raster views produced for one draw group.
#define AGES_VSM_MAX_VIEWS_PER_GROUP 48u

#define AGES_VSM_DIRTY_PAGE_FLAGS_NUM_SLICES 6u

#define AGES_VSM_PREFILTERED_DISTANT_BORDER_SIZE 1u

#define AGES_VSM_LOG2_RECEIVER_MASK_SIZE 3u
#define AGES_VSM_RECEIVER_MASK_SIZE 8u
#define AGES_VSM_RECEIVER_MASK_MASK 7u
#define AGES_VSM_RECEIVER_MASK_SUBMASK 3u

// Page table layout in a 2D texture: level 0, with the mips below it.
#define AGES_VSM_PAGE_TABLE_TEX2D_SIZE_X 128u
#define AGES_VSM_PAGE_TABLE_TEX2D_SIZE_Y 192u

#define AGES_VSM_VISUALIZE_NONE                     0
#define AGES_VSM_VISUALIZE_SHADOW_FACTOR            (1 << 0)
#define AGES_VSM_VISUALIZE_CLIPMAP_OR_MIP           (1 << 1)
#define AGES_VSM_VISUALIZE_VIRTUAL_PAGE             (1 << 2)
#define AGES_VSM_VISUALIZE_CACHED_PAGE              (1 << 3)
#define AGES_VSM_VISUALIZE_SMRT_RAY_COUNT           (1 << 4)
#define AGES_VSM_VISUALIZE_CLIPMAP_VIRTUAL_SPACE    (1 << 5)
#define AGES_VSM_VISUALIZE_GENERAL_DEBUG            (1 << 6)
#define AGES_VSM_VISUALIZE_DIRTY_PAGE               (1 << 7)
#define AGES_VSM_VISUALIZE_GPU_INVALIDATED_PAGE     (1 << 8)
#define AGES_VSM_VISUALIZE_MERGED_PAGE              (1 << 9)
#define AGES_VSM_VISUALIZE_RECEIVER_MASK            (1 << 13)
#define AGES_VSM_VISUALIZE_STATIC_MASK              (1 << 14)

// Bias used to store negative clip levels in less than 32 bits.
#define AGES_VSM_PACKED_CLIP_LEVEL_BIAS 1024

#define AGES_VSM_PROJ_FLAG_CURRENT_DISTANT_LIGHT       (1u << 0)
#define AGES_VSM_PROJ_FLAG_UNCACHED                    (1u << 1)
#define AGES_VSM_PROJ_FLAG_UNREFERENCED                (1u << 2)
#define AGES_VSM_PROJ_FLAG_IS_COARSE_CLIP_LEVEL        (1u << 3)
#define AGES_VSM_PROJ_FLAG_IS_FIRST_PERSON_SHADOW      (1u << 4)
#define AGES_VSM_PROJ_FLAG_USE_RECEIVER_MASK           (1u << 5)
#define AGES_VSM_PROJ_FLAG_FORCE_CACHE_DYNAMIC_COARSE  (1u << 6)
#define AGES_VSM_PROJ_FLAG_HAS_PREFILTERED_DISTANT     (1u << 7)

#define AGES_VSM_INVALIDATION_PAYLOAD_FLAG_BITS 8u

#define AGES_VSM_STAT_REQUESTED_THIS_FRAME_PAGES                 0
#define AGES_VSM_STAT_STATIC_CACHED_PAGES                        1
#define AGES_VSM_STAT_STATIC_INVALIDATED_PAGES                   2
#define AGES_VSM_STAT_DYNAMIC_CACHED_PAGES                       3
#define AGES_VSM_STAT_DYNAMIC_INVALIDATED_PAGES                  4
#define AGES_VSM_STAT_EMPTY_PAGES                                5
#define AGES_VSM_STAT_NUM_PAGES_TO_MERGE                        12
#define AGES_VSM_STAT_NUM_PAGES_TO_CLEAR                        13
#define AGES_VSM_STAT_NUM_HZB_PAGES_BUILT                       14
#define AGES_VSM_STAT_ALLOCATED_NEW                             15
#define AGES_VSM_STAT_WPO_CONSIDERED_PAGES                      21
#define AGES_VSM_STAT_OVERFLOW_FLAGS                            22
#define AGES_VSM_STAT_PREFILTERED_DISTANT_PAGES                 23
#define AGES_VSM_STAT_NUM                                       26

#define AGES_VSM_STAT_OVERFLOW_FLAG_MARKING_JOB_QUEUE    (1u << 0)
#define AGES_VSM_STAT_OVERFLOW_FLAG_OPP_MAX_LIGHTS       (1u << 1)
#define AGES_VSM_STAT_OVERFLOW_FLAG_PAGE_POOL            (1u << 2)
#define AGES_VSM_STAT_OVERFLOW_FLAG_VISIBLE_INSTANCES    (1u << 3)

// Physical page metadata (24 B).
struct AgesVsmPageMetadata
{
    uint  flags;                          // AGES_VSM_FLAG_* and AGES_VSM_EXTENDED_FLAG_*
    uint  lastRequestedSceneFrameNumber;
    uint  vsmId;                          // virtual page referencing this physical page
    uint  mipLevel;
    uint2 pageAddress;
};

// mipMode: 1 even mips only, 2 odd mips only.
uint AgesVsmGetMipLevelLocal(float footprint, uint mipMode, float shadowMapResolutionLodBias,
                             float globalResolutionLodBias, float extraBias)
{
    float mipLevelFloat = log2(footprint) + shadowMapResolutionLodBias + globalResolutionLodBias + extraBias;
    uint mipLevel = uint(max(floor(mipLevelFloat), 0.0f));
    mipLevel = min(mipLevel, uint(AGES_VSM_MAX_MIP_LEVELS - 1));

    if (mipMode == 1u)
        mipLevel &= ~1u;
    else if (mipMode == 2u)
        mipLevel |= 1u;

    return mipLevel;
}

#endif // AGES_VSM_DEFINITIONS_HLSL
