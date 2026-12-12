// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shadow-map ids, resource sizes, render views and the constants.
#ifndef AGES_VSM_ARRAY_H
#define AGES_VSM_ARRAY_H

#include "epic/vsm_setup.h"

namespace ages {
namespace vsm {

// What the configuration fixes about the pool and the page table.
struct PoolLayout {
    uint32_t pages_x, pages_y;  // physical pool, in pages
    uint32_t pages;             // pages_x * pages_y
    uint32_t table_entries_per_row;
    uint32_t max_full_maps;
};
PoolLayout pool_layout(const ages_vsm_config& config);

// Ids of one frame: single-page maps in [0, 8192), full maps above.
struct IdAllocator {
    uint32_t single = 0;
    uint32_t full = 0;
    // First id of `count` consecutive ones, or -1 if none are left.
    int32_t alloc(bool single_page, uint32_t count, uint32_t max_full);
    uint32_t slots() const { return AGES_VSM_MAX_SINGLE_PAGE_MAPS + full; }
};

// High-water marks that size the page table and the receiver mask.
struct ResourceNeeds {
    uint32_t full_maps;
    uint32_t directional_maps;
    uint32_t caster_slots;
};
uint32_t page_table_rows(const PoolLayout& layout, uint32_t full_maps);
// Everything but size, version, generation and flags.
void describe_resources(const ages_vsm_config& config, const ResourceNeeds& needs, ages_vsm_resource_desc* out);
uint32_t dynamic_word_count(uint32_t caster_slots);

uint32_t entry_mip_count(const CacheEntry& e);
// One view per map and mip; returns how many were written to `out`.
uint32_t write_raster_views(const SetupParams& params, const CacheEntry& e, const ages_vsm_light_desc& light,
                            bool prev_data, ages_vsm_raster_view* out);

struct ConstantsInput {
    uint32_t num_full_maps;
    uint32_t num_single_maps;
    uint32_t num_slots;
    uint32_t directional_light_ids;
};
void write_frame_constants(const SetupParams& params, const ages_vsm_resource_desc& resources,
                           const ConstantsInput& in, ages_vsm_frame_constants* out);

}  // namespace vsm
}  // namespace ages

#endif
