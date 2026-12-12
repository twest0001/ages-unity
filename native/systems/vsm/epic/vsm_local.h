// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowSceneRenderer.cpp
// Original: Engine/Source/Runtime/Renderer/Private/ShadowSetup.cpp
// Original: Engine/Shaders/Shared/VirtualShadowMapDefinitions.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Local lights: one map for a spot, six cube faces for a point light.
#ifndef AGES_VSM_LOCAL_H
#define AGES_VSM_LOCAL_H

#include "epic/vsm_setup.h"
#include "src/vsm_types.h"

namespace ages {
namespace vsm {

constexpr uint32_t kCubeFaces = 6;

inline uint32_t local_map_count(int32_t type) { return type == AGES_VSM_LIGHT_POINT ? kCubeFaces : 1u; }

// Resolution bias of a local light: still and moving values blended, plus its own.
double local_light_res_bias(const ages_vsm_config& config, const Light& l);

// The finest mip a view can need from a light, estimated from the light's size
// on screen. `res_bias` is the light's bias without the global one.
uint32_t local_view_mip(const SetupParams& params, const ages_vsm_view_desc& view, const ages_vsm_light_desc& light,
                        double res_bias);

// Updates the light's cache entry and writes its records and render parameters.
// min_mip is the finest mip over all views using the light this frame.
void local_setup(const SetupParams& params, CacheEntry* entry, const ages_vsm_light_desc& light, uint32_t min_mip,
                 double res_bias, uint32_t light_slot, uint32_t view_slot);

}  // namespace vsm
}  // namespace ages

#endif
