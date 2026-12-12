// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Public/Channels/MovieSceneChannel.h (FCycleParams),
//   MovieScene/Private/Channels/MovieSceneCurveChannelImpl.cpp (CycleTime)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Cycle helpers shared by the curve and stepped evaluators.
#ifndef AGES_CINE_CURVE_MATH_HPP
#define AGES_CINE_CURVE_MATH_HPP

#include "ages/ages_cine.h"

namespace cine_epic {

struct CycleParams {
    double  time;         /* inside the key range */
    double  value_offset; /* cycle-with-offset accumulation */
    int32_t cycle_count;  /* negative before the first key */
    int32_t duration;     /* ticks */
    bool    mirror;       /* oscillation, odd cycle */
};

CycleParams cycle_time(int32_t min_tick, int32_t max_tick, double time);
void oscillate(CycleParams& params, int32_t min_tick, int32_t max_tick);
/* Index of the last key at or before floor(time), or -1. */
int64_t key_before(const ages_cine_key* keys, uint32_t count, double time);

} // namespace cine_epic

#endif /* AGES_CINE_CURVE_MATH_HPP */
