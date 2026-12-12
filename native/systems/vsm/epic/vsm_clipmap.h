// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Directional lights: the clipmap of one (view, light) pair.
#ifndef AGES_VSM_CLIPMAP_H
#define AGES_VSM_CLIPMAP_H

#include "epic/vsm_setup.h"

namespace ages {
namespace vsm {

struct ClipmapLevels {
    int32_t first;  // absolute level of the finest map
    uint32_t count;
};

// The levels a view needs; decides the entry's map count before setup.
ClipmapLevels clipmap_level_range(const ages_vsm_config& config, const ages_space& space,
                                  const ages_vsm_view_desc& view);

// Places every level around the camera, updates the entry's cache state and
// writes its projection records and render parameters. Touches only `entry`.
void clipmap_setup(const SetupParams& params, CacheEntry* entry, const ages_vsm_light_desc& light, double mobility,
                   const ages_vsm_view_desc& view, uint32_t light_slot, uint32_t view_slot);

}  // namespace vsm
}  // namespace ages

#endif
