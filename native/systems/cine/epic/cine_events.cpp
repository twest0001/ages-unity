// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieSceneTracks/Private/Evaluation/MovieSceneEventTemplate.cpp
//   (FMovieSceneEventSectionTemplate::EvaluateSwept), MovieSceneTracks/Private/Systems/MovieSceneEventSystems.cpp
//   (play-order sorting)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: the swept range is given as two positions; keys are written as
// indices in play order and found by binary search.

#include "ages/epic/ages_cine_epic.h"

namespace {

/* First index whose tick is >= value (or > value when `after`). */
uint32_t search(const ages_cine_event_key* keys, uint32_t count, double value, bool after)
{
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const double tick = keys[mid].tick;
        if (after ? tick <= value : tick < value) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

} // namespace

extern "C" uint32_t ages_cine_epic_sweep_events(const ages_cine_event_key* keys, uint32_t count, double from, double to,
                                                int32_t include_from, uint32_t* out_indices, uint32_t capacity)
{
    const bool backwards = from > to;
    // The swept range is [begin, end) over key indices.
    const uint32_t begin = backwards ? search(keys, count, to, false) : search(keys, count, from, !include_from);
    const uint32_t end = backwards ? search(keys, count, from, include_from != 0) : search(keys, count, to, true);
    if (end <= begin) return 0;

    const uint32_t crossed = end - begin;
    for (uint32_t i = 0; i < crossed && i < capacity; ++i) out_indices[i] = backwards ? end - 1 - i : begin + i;
    return crossed;
}
