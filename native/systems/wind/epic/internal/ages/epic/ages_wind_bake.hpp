// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindMeshAnalyzer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Mesh and skeleton -> skeleton asset records (src/wind_asset.hpp).
#ifndef AGES_EPIC_WIND_BAKE_HPP
#define AGES_EPIC_WIND_BAKE_HPP

#include "ages/ages_wind.h"
#include "ages/core/host.hpp"

namespace ages {
namespace wind {
namespace bake {

// `input` has been validated (counts, ranges, finite values, parent order).
// Writes header and bones to `out`.
ages_result build_skeleton(const ages::Host& host, const ages_wind_bake_input& input, float meters_per_unit,
                           const ages_vec3& up, const ages_writer& out);

}  // namespace bake
}  // namespace wind
}  // namespace ages

#endif
