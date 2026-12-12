// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/ShadowScene.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A light that was added or moved ramps from mobile (1) back to still (0).
#ifndef AGES_VSM_MOBILITY_H
#define AGES_VSM_MOBILITY_H

#include "src/vsm_types.h"

namespace ages {
namespace vsm {

inline void light_moved(Light* l)
{
    l->first_active_frame = kNoFrame;
    l->mobility = 1.0f;
    l->active = 1;
}

// Once per rendered frame.
inline void light_update_mobility(Light* l, uint32_t frame, uint32_t active_frames)
{
    if (!l->active) return;
    if (l->first_active_frame == kNoFrame) {
        l->first_active_frame = frame;
        l->mobility = 1.0f;
        return;
    }
    const uint32_t age = frame - l->first_active_frame;
    if (age < active_frames) {
        l->mobility = 1.0f - static_cast<float>(age) / static_cast<float>(active_frames);
    } else {
        l->mobility = 0.0f;
        l->active = 0;
    }
}

}  // namespace vsm
}  // namespace ages

#endif
