// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/PerlinNoise.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: only the 1D noise; TArrayView -> pointer + count;
// FMath::PerlinNoise1D is ported here as perlin_noise_1d (see the .cpp).
#ifndef AGES_AG_EPIC_DSP_PERLIN_NOISE_HPP
#define AGES_AG_EPIC_DSP_PERLIN_NOISE_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace dsp {

float perlin_noise_1d(float x);
// Sum of `num_octaves` (> 0) octaves, normalised to (-1, 1).
float perlin_value_noise_1d(float x, int32_t num_octaves);
void perlin_value_noise_1d_buffer(const float* x, float offset, int32_t num_octaves, float* out, int32_t num);

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
