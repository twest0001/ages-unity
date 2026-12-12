// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/MegaLights/{MegaLights.cpp,MegaLightsSampling.cpp,
//           MegaLightsResolve.cpp,MegaLightsDenoising.cpp,MegaLightsRayTracing.cpp},
//           Engine/Shaders/Private/MegaLights/MegaLightsLightPowerDelta.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The ported CPU rules of the manylight system: settings defaults and clamps,
// sample and downsample layouts, and the light power history ratio.

#ifndef AGES_MANYLIGHT_EPIC_H
#define AGES_MANYLIGHT_EPIC_H

#include "ages/ages_manylight.h"

AGES_BEGIN_C

/* The source's console-variable defaults. Fills every field but size/version. */
void ages_manylight_epic_quality_defaults(ages_manylight_quality* q);
/* Clamps every field to a usable range (NaN becomes the default). */
void ages_manylight_epic_quality_clamp(ages_manylight_quality* q);
/* 1 -> 1x1, 2..3 -> 2x1, >= 4 -> 2x2. */
void ages_manylight_epic_sample_layout(uint32_t samples_per_pixel, uint32_t* out_x, uint32_t* out_y);
/* Mode 0 -> 1x1, 1 -> 2x1, 2 -> 2x2. */
void ages_manylight_epic_downsample_factor(uint32_t mode, uint32_t* out_x, uint32_t* out_y);
/* previous * pre_exposure_correction / max(current, 0.01). */
float ages_manylight_epic_power_history_ratio(float previous_power, float current_power, float pre_exposure_correction);

AGES_END_C

#endif /* AGES_MANYLIGHT_EPIC_H */
