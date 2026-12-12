// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.h
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowSceneRenderer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-frame values every light setup reads.
#ifndef AGES_VSM_SETUP_H
#define AGES_VSM_SETUP_H

#include "epic/vsm_cache.h"
#include "src/vsm_types.h"

namespace ages {
namespace vsm {

struct SetupParams {
    const ages_vsm_config* config;
    const ages_space* space;
    uint32_t frame_number;
    float global_lod_bias; // dynamic resolution
    bool cache_enabled;
};

// A resolution bias that ramps from the moving value to the still one.
inline double interpolate_resolution_bias(double still, double moving, double mobility)
{
    return lerp(still, max_d(still, moving), mobility);
}

}  // namespace vsm
}  // namespace ages

#endif
