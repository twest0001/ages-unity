// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Private/MetasoundOperatorSettings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Only the block-size computation of FOperatorSettings::Update/RoundToAligned.
//  - ensureMsgf fallbacks stay silent; a huge or NaN quotient clamps.
#include "epic/graph/settings.hpp"

#include "ages/ages_audiograph.h"

namespace ages {
namespace ag {

int32_t block_frames_for(int32_t sample_rate, float target_block_rate)
{
    constexpr int32_t kAlignment = (int32_t)AGES_AG_BLOCK_ALIGN; // float vector width
    constexpr int32_t kMin = (int32_t)AGES_AG_MIN_BLOCK_FRAMES, kMax = (int32_t)AGES_AG_MAX_BLOCK_FRAMES;
    constexpr float kDefaultSampleRate = 48000.0f, kMinimumTargetBlockRate = 1.0f;

    const float rate = sample_rate > 0 ? (float)sample_rate : kDefaultSampleRate;
    const float block_rate = target_block_rate >= kMinimumTargetBlockRate ? target_block_rate : kMinimumTargetBlockRate;
    const float target = rate / block_rate;
    // FMath::RoundToInt for a positive value, then round to the alignment.
    int32_t frames = target < (float)(2 * kMax) ? (int32_t)(target + 0.5f) : kMax;
    frames += kAlignment / 2;
    frames -= frames % kAlignment;
    return frames < kMin ? kMin : frames > kMax ? kMax : frames;
}

} // namespace ag
} // namespace ages
