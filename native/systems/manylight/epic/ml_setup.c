// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/MegaLights/MegaLights.cpp (sample and downsample layouts),
//           Engine/Shaders/Private/MegaLights/MegaLightsLightPowerDelta.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_manylight_epic.h"

void ages_manylight_epic_sample_layout(uint32_t samples_per_pixel, uint32_t* out_x, uint32_t* out_y)
{
    *out_x = samples_per_pixel >= 2 ? 2u : 1u;
    *out_y = samples_per_pixel >= 4 ? 2u : 1u;
}

void ages_manylight_epic_downsample_factor(uint32_t mode, uint32_t* out_x, uint32_t* out_y)
{
    *out_x = mode >= 1 ? 2u : 1u;
    *out_y = mode >= 2 ? 2u : 1u;
}

float ages_manylight_epic_power_history_ratio(float previous_power, float current_power, float pre_exposure_correction)
{
    const float floor_power = 0.01f;
    return previous_power * pre_exposure_correction / (current_power > floor_power ? current_power : floor_power);
}
