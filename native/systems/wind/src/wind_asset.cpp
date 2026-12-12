// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Validation of the untrusted skeleton asset blob (layout: wind_asset.hpp).
#include "wind_asset.hpp"

#include <string.h>

#include "ages/core/blob.hpp"
#include "wind_math.hpp"

namespace ages {
namespace wind {
namespace {

bool finite(float x) { return fabsf_(x) <= 3.402823466e38f; }  // false for NaN
bool finite3(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool non_negative(float x) { return x >= 0.0f && finite(x); }

bool bone_ok(const AssetBone& b, uint32_t index, uint32_t group_count)
{
    if (index == 0u ? b.parent != -1 : (b.parent < 0 || static_cast<uint32_t>(b.parent) >= index)) return false;
    if (b.group >= group_count) return false;
    if (!(b.chain_ratio >= 0.0f && b.chain_ratio <= 1.0f)) return false;
    if (!(b.height_ratio >= 0.0f && b.height_ratio <= 1.0f)) return false;
    if (!(b.subtree_leaf_fraction >= 0.0f && b.subtree_leaf_fraction <= 1.0f)) return false;
    if (!non_negative(b.chain_length_m) || !non_negative(b.segment_length_m) || !non_negative(b.longest_path_m) ||
        !non_negative(b.subtree_mass_kg) || !non_negative(b.subtree_inertia_com) ||
        !non_negative(b.subtree_drag_area_m2))
        return false;
    if (!finite3(b.bind_pos_m) || !finite3(b.subtree_com_offset_m) || !finite3(b.subtree_cop_offset_m)) return false;
    const ages_quat q = b.bind_rot;
    const float norm = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return norm > 0.99f && norm < 1.01f;
}

}  // namespace

ages_result asset_validate(const void* data, uint64_t size)
{
    if (!data || size < sizeof(AssetHeader)) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);  // may be unaligned
    AssetHeader h;
    memcpy(&h, bytes, sizeof(h));
    if (h.magic != kAssetMagic) return AGES_ERR_CORRUPT_DATA;
    if (h.version != kAssetVersion) return AGES_ERR_VERSION;
    if (h.bone_count == 0u || h.bone_count > AGES_WIND_MAX_BONES) return AGES_ERR_CORRUPT_DATA;
    if (h.group_count == 0u || h.group_count > AGES_WIND_MAX_GROUPS) return AGES_ERR_CORRUPT_DATA;
    const uint64_t expected = sizeof(AssetHeader) + uint64_t(h.bone_count) * sizeof(AssetBone);
    if (size != expected || h.total_size != expected) return AGES_ERR_CORRUPT_DATA;
    if (ages::crc32(bytes + sizeof(AssetHeader), expected - sizeof(AssetHeader)) != h.crc32)
        return AGES_ERR_CORRUPT_DATA;
    if (!non_negative(h.height_m) || !non_negative(h.bounds_radius_m) || !non_negative(h.mass_kg) ||
        !non_negative(h.drag_area_m2))
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.bone_count; ++i) {
        AssetBone bone;
        memcpy(&bone, bytes + sizeof(AssetHeader) + uint64_t(i) * sizeof(AssetBone), sizeof(bone));
        if (!bone_ok(bone, i, h.group_count)) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

}  // namespace wind
}  // namespace ages
