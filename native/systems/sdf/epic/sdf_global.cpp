// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/GlobalDistanceField.cpp (GetClipmapResolution, GetClipmapExtent,
//           GetUpdateFrequencyForClipmap, GetMinMeshSDFRadius, GetPageAtlasSizeInPages)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Changes: settings are arguments instead of console variables; the outer
 * clipmap's half extent is the view distance for any clipmap count (UE divides by
 * exponent^3, which is the same for its default of four). */
#include "ages/epic/ages_sdf_epic.h"

extern "C" uint32_t ages_sdf_epic_clipmap_resolution(uint32_t requested)
{
    const uint32_t step = 4u * AGES_SDF_UNIQUE_PAGE_SIZE;
    if (!requested) requested = 1u;
    return (requested + step - 1u) / step * step;
}

extern "C" float ages_sdf_epic_clipmap_half_extent(float view_distance, float distance_exponent, uint32_t clipmap_count,
                                                   uint32_t clipmap)
{
    float extent = view_distance;
    for (uint32_t i = clipmap + 1u; i < clipmap_count; ++i) extent /= distance_exponent;
    return extent;
}

extern "C" void ages_sdf_epic_update_frequency(uint32_t clipmap, uint32_t clipmap_count, uint32_t updates_per_frame,
                                               uint32_t* out_frequency, uint32_t* out_phase)
{
    const uint32_t per_frame = updates_per_frame < clipmap_count ? updates_per_frame : clipmap_count;
    // The first N - 1 clipmaps update every frame; the others take turns.
    if (per_frame && clipmap < per_frame - 1u) {
        *out_frequency = 1u;
        *out_phase = 0u;
        return;
    }
    const uint32_t rem = clipmap - (per_frame ? per_frame - 1u : 0u);
    *out_frequency = clipmap == clipmap_count - 1u ? 1u << rem : 2u << rem;
    *out_phase = (1u << rem) - 1u;
}

extern "C" float ages_sdf_epic_min_object_radius(float voxel_size, float meters_per_unit)
{
    const float absolute = 0.2f / meters_per_unit;  // UE: 20 cm  AGES-AXIS-OK: unit conversion
    const float voxels = 0.5f * voxel_size;
    return absolute > voxels ? absolute : voxels;
}

extern "C" void ages_sdf_epic_page_atlas_size(uint32_t pages_per_edge, uint32_t clipmap_count, uint32_t layers,
                                              float occupancy, uint32_t out_pages[3])
{
    const float clamped = occupancy < 0.1f ? 0.1f : occupancy > 1.0f ? 1.0f : occupancy;
    const float table = float(pages_per_edge) * float(pages_per_edge) * float(pages_per_edge) * float(clipmap_count) *
                        float(layers);
    const uint32_t required = uint32_t(__builtin_ceilf(table * clamped));
    const uint32_t per_slice = AGES_SDF_ATLAS_PAGES_XY * AGES_SDF_ATLAS_PAGES_XY;
    out_pages[0] = AGES_SDF_ATLAS_PAGES_XY;
    out_pages[1] = AGES_SDF_ATLAS_PAGES_XY;
    out_pages[2] = (required + per_slice - 1u) / per_slice;  // AGES-AXIS-OK: atlas space
}
