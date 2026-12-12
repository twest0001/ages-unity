// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The skeleton asset blob: written by the bake (track B), read by species_create
// (track A). Lead-owned contract. Little-endian, no pointers:
//   AssetHeader, then bone_count x AssetBone, parents before children.
// Lengths are metres, in the species' local space with the host's axes.
// The blob is untrusted: validate everything in asset_validate before use.
#ifndef AGES_WIND_ASSET_HPP
#define AGES_WIND_ASSET_HPP

#include <stdint.h>

#include "ages/ages_wind.h"

namespace ages {
namespace wind {

constexpr uint32_t kAssetMagic = AGES_FOURCC('A', 'G', 'W', 'S');
constexpr uint32_t kAssetVersion = 1u;

struct AssetHeader {
    uint32_t magic;           // kAssetMagic
    uint32_t version;         // kAssetVersion
    uint32_t total_size;      // sizeof(AssetHeader) + bone_count * sizeof(AssetBone)
    uint32_t crc32;           // ages::crc32 of every byte after this header
    uint32_t bone_count;      // 1 .. AGES_WIND_MAX_BONES
    uint32_t group_count;     // 1 .. AGES_WIND_MAX_GROUPS
    float height_m;           // extent along space.up from the root; >= 0
    float bounds_radius_m;    // about the root
    float mass_kg;
    float drag_area_m2;
    uint32_t _pad0;
    uint32_t _pad1;
};
static_assert(sizeof(AssetHeader) == 48, "asset header layout");

// "Subtree" values include the bone and everything outboard of it (UE).
struct AssetBone {
    int32_t parent;            // -1 for bone 0 only; otherwise < own index
    uint32_t group;            // < group_count
    float chain_ratio;         // 0 .. 1: index in its chain / (chain length - 1)
    float chain_length_m;      // arc length of that chain
    ages_vec3 bind_pos_m;
    float segment_length_m;    // distance to the parent; 0 for the root
    ages_quat bind_rot;        // unit
    float longest_path_m;      // longest path through the bone within its group
    float subtree_mass_kg;     // >= 0
    float subtree_inertia_com; // kg m2, about the subtree centre of mass
    float subtree_drag_area_m2;
    ages_vec3 subtree_com_offset_m;  // from bind_pos_m
    float subtree_leaf_fraction;     // 0 .. 1
    ages_vec3 subtree_cop_offset_m;  // centre of pressure, from bind_pos_m
    float height_ratio;              // 0 .. 1 along space.up (trunk taper)
};
static_assert(sizeof(AssetBone) == 96, "asset bone layout");

// Implemented by track A in wind_asset.cpp. AGES_OK, AGES_ERR_VERSION or
// AGES_ERR_CORRUPT_DATA: magic, version, sizes, CRC, counts, parent order,
// group range, finite values, non-negative masses and lengths, unit rotations.
ages_result asset_validate(const void* data, uint64_t size);

}  // namespace wind
}  // namespace ages

#endif
