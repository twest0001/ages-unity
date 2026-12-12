// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Channels/MovieSceneBoolChannel.cpp (Evaluate),
//   MovieSceneByteChannel.cpp, MovieSceneIntegerChannel.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: one evaluator for every stepped type, values held as doubles.

#include "ages/epic/ages_cine_epic.h"

#include "cine_curve_math.hpp"

extern "C" int32_t ages_cine_epic_stepped_eval(const ages_cine_channel_desc* channel, const ages_cine_key* all_keys,
                                               double time, double* out_value)
{
    const uint32_t count = channel->key_count;
    if (count == 0) {
        if (!(channel->flags & AGES_CINE_CHANNEL_HAS_DEFAULT)) return 0;
        *out_value = channel->default_value;
        return 1;
    }
    const ages_cine_key* keys = all_keys + channel->first_key;
    const int32_t min_tick = keys[0].tick, max_tick = keys[count - 1].tick;
    const bool pre = time < min_tick;
    const bool post = time > max_tick;
    const int32_t extrap = pre ? channel->pre_extrap : (post ? channel->post_extrap : AGES_CINE_EXTRAP_CONSTANT);
    if (pre || post) {
        if (extrap == AGES_CINE_EXTRAP_NONE) return 0;
        if (extrap == AGES_CINE_EXTRAP_CONSTANT || extrap == AGES_CINE_EXTRAP_LINEAR) {
            *out_value = pre ? keys[0].value : keys[count - 1].value;
            return 1;
        }
    }

    // Stepped values do not accumulate, so cycle-with-offset behaves as cycle.
    cine_epic::CycleParams params = cine_epic::cycle_time(min_tick, max_tick, time);
    if ((pre || post) && extrap == AGES_CINE_EXTRAP_OSCILLATE) cine_epic::oscillate(params, min_tick, max_tick);

    const int64_t index = cine_epic::key_before(keys, count, params.time);
    *out_value = keys[index < 0 ? 0 : index].value;
    return 1;
}
