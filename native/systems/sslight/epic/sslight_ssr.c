// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/ScreenSpaceRayTracing.cpp,
//           Engine/Shaders/Private/SSRT/SSRTReflections.usf (quality tiers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_sslight_epic.h"

void ages_sslight_epic_ssr_tier(int32_t quality, uint32_t* out_steps, uint32_t* out_rays)
{
    static const uint32_t steps[4] = {8u, 16u, 8u, 12u};
    static const uint32_t rays[4] = {1u, 1u, 4u, 12u};
    const int32_t i = quality < 1 ? 0 : (quality > 4 ? 3 : quality - 1);
    *out_steps = steps[i];
    *out_rays = rays[i];
}

float ages_sslight_epic_ssr_roughness_mask_scale(float max_roughness, int32_t quality)
{
    float m = max_roughness;
    if (!(m >= 0.01f)) m = 0.01f;
    if (m > 1.0f) m = 1.0f;
    return (-2.0f / m) * (quality < 3 ? 2.0f : 1.0f);
}

float ages_sslight_epic_ssr_frame_random(uint32_t frame_index)
{
    return (float)((frame_index % 8u) * 1551u);
}
