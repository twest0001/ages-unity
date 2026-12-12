// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.h
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.cpp
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// GPU-side layouts the library writes: the 368-byte projection record and the
// 512-byte frame constants. The GPU kernels (Track B) read both.
//
// Frame constants, word offsets in ages_vsm_frame_constants.words. Order and
// packing: the scalar and vector members of the uniform parameter block in
// declaration order under HLSL cbuffer rules (a float4 starts a 4-word row, an
// int2 does not cross one). Textures, buffers and samplers are not in the blob.
//
//   word  type    name
//      0  uint    NumFullShadowMaps
//      1  uint    NumSinglePageShadowMaps
//      2  uint    MaxPhysicalPages
//      3  uint    NumShadowMapSlots
//      4  uint    StaticCachedArrayIndex
//      5  uint    StaticHZBArrayIndex
//      6  uint    PhysicalPageRowMask
//      7  uint    PhysicalPageRowShift
//      8  uint    PackedShadowMaskMaxLightCount
//     12  float4  RecPhysicalPoolSize
//     16  int2    PhysicalPoolSize
//     18  int2    PhysicalPoolSizePages
//     20  uint    PageTableRowShift
//     21  uint    PageTableRowMask
//     24  float4  PageTableTextureSizeInvSize
//     28  float4  PageReceiverMaskTextureSizeInvSize
//     32  uint    bExcludeNonClusteredFromCoarsePages
//     33  float   CoarsePagePixelThresholdDynamic
//     34  float   CoarsePagePixelThresholdStatic
//     35  float   CoarsePagePixelThresholdDynamicCluster
//     36  uint    SceneFrameNumber
//     37  float   GlobalResolutionLodBias
//     38  int     MipModeLocal
//     39  float   ScreenRayLength
//     40  float   NormalBias
//     41  uint    SMRTAdaptiveRayCount
//     42  int     SMRTRayCountLocal
//     43  int     SMRTSamplesPerRayLocal
//     44  float   SMRTExtrapolateMaxSlopeLocal
//     45  float   SMRTTexelDitherScaleLocal
//     46  float   SMRTMaxSlopeBiasLocal
//     47  float   SMRTCotMaxRayAngleFromLight
//     48  int     SMRTRayCountDirectional
//     49  int     SMRTSamplesPerRayDirectional
//     50  float   SMRTExtrapolateMaxSlopeDirectional
//     51  float   SMRTTexelDitherScaleDirectional
//     52  float   SMRTRayLengthScaleDirectional
//     53  uint    SMRTHairRayCount
//     56  float4  RecFilterablePhysicalPoolSize
//     60  uint    MaxLightGridEntryIndex
//     61  uint    DirectionalLightIdCount
//     62..127     zero
#ifndef AGES_VSM_GPU_LAYOUT_H
#define AGES_VSM_GPU_LAYOUT_H

#include <float.h>
#include <stdint.h>
#include <string.h>

#include "ages/ages_vsm.h"

namespace ages {
namespace vsm {

constexpr uint32_t kProjFlagUncached = 1u << 1;
constexpr uint32_t kProjFlagUnreferenced = 1u << 2;
constexpr uint32_t kProjFlagCoarseClipLevel = 1u << 3;
constexpr uint32_t kProjFlagUseReceiverMask = 1u << 5;
constexpr uint32_t kProjFlagForceCacheDynamicCoarse = 1u << 6;

constexpr int32_t kPackedClipLevelBias = 1024;
constexpr uint32_t kNotAClipmap = 0xFFFFFFFFu;

// ((primary view + 1) << 16) | (persistent view + 1); 0 = invalid.
inline int32_t pack_culling_view_id(uint32_t primary_view, uint32_t persistent_view)
{
    return static_cast<int32_t>((((primary_view + 1u) & 0xFFFFu) << 16) | ((persistent_view + 1u) & 0xFFFFu));
}

inline uint32_t pack_clipmap_level(int32_t first_level, uint32_t index, uint32_t count_remaining)
{
    return (static_cast<uint32_t>(first_level + static_cast<int32_t>(index) + kPackedClipLevelBias) << 16) |
           (index << 8) | count_remaining;
}

// One projection record, same field order and size as the original struct.
struct ProjectionRecord {
    float shadow_view_to_clip[16];
    float translated_world_to_shadow_uv[16];
    float shadow_uv_to_translated_world[16];
    float translated_world_to_shadow_uv_normal[16];
    float light_direction[3];
    uint32_t light_type;
    float pre_view_translation_high[3];
    float light_radius;
    float pre_view_translation_low[3];
    float resolution_lod_bias;
    float clipmap_world_origin_offset[3];
    float light_source_radius;
    int32_t clipmap_corner_relative_offset[2];
    uint32_t clipmap_level_packed;
    int32_t packed_culling_view_id;
    uint32_t flags;
    float clipmap_wpo_disable_distance_sq;
    float texel_dither_scale;
    uint32_t min_mip_level;
    int32_t light_id;
    float dynamic_depth_cull_range[2];
    uint32_t _pad;
};
static_assert(sizeof(ProjectionRecord) == AGES_VSM_PROJECTION_RECORD_SIZE, "projection record size");

inline ProjectionRecord default_projection_record()
{
    ProjectionRecord r;
    memset(&r, 0, sizeof r);
    r.light_id = -1;
    r.dynamic_depth_cull_range[1] = FLT_MAX;
    return r;
}

// Appends values to the constants blob with cbuffer packing.
class ConstantsWriter {
public:
    explicit ConstantsWriter(ages_vsm_frame_constants* out) : out_(out) { memset(out, 0, sizeof(*out)); }
    void u32(uint32_t v) { push(&v, 1); }
    void i32(int32_t v) { push(&v, 1); }
    void f32(float v) { push(&v, 1); }
    void int2(int32_t x, int32_t y)
    {
        const int32_t v[2] = {x, y};
        if ((at_ & 3u) == 3u) ++at_;
        push(v, 2);
    }
    void float4(float x, float y, float z, float w)
    {
        const float v[4] = {x, y, z, w};
        at_ = (at_ + 3u) & ~3u;
        push(v, 4);
    }
    uint32_t at() const { return at_; }

private:
    void push(const void* v, uint32_t n)
    {
        if (at_ + n <= AGES_VSM_FRAME_CONSTANT_WORDS) memcpy(out_->words + at_, v, n * 4u);
        at_ += n;
    }
    ages_vsm_frame_constants* out_;
    uint32_t at_ = 0;
};

}  // namespace vsm
}  // namespace ages

#endif
