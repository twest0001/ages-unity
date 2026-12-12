// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Foliage/Private/ProceduralFoliageTile.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Procedural foliage: one tile's ecosystem simulation and its placement filters.
// Arguments are validated by the caller (src/wind_foliage_api.cpp).
#ifndef AGES_EPIC_WIND_FOLIAGE_HPP
#define AGES_EPIC_WIND_FOLIAGE_HPP

#include "ages/ages_wind.h"
#include "ages/core/host.hpp"

namespace ages {
namespace wind {
namespace foliage {

ages_result simulate_tile(const ages::Host& host, const ages_wind_foliage_type* types, uint32_t type_count,
                          const ages_wind_tile_desc& tile, const ages_wind_foliage_instance* blockers,
                          uint32_t blocker_count, ages_wind_foliage_instance* out, uint32_t capacity,
                          uint32_t* out_count);

void place(const ages_space& space, const ages_wind_foliage_type* types, const ages_wind_tile_desc& tile,
           const ages_wind_foliage_instance* instances, const ages_wind_ground_hit* hits, uint32_t count,
           ages_transform* out_transforms, uint32_t* out_source, uint32_t* out_count);

}  // namespace foliage
}  // namespace wind
}  // namespace ages

#endif
