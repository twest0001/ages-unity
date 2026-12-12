// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieSceneTracks/Private/Sections/MovieSceneSkeletalAnimationSection.cpp
//   (FMovieSceneSkeletalAnimationParams::MakeTransform, MapTimeToAnimation),
//   Engine/Source/Runtime/MovieScene/Private/Sections/MovieSceneSectionTimingParameters.cpp
//   (FMovieSceneSectionTimingParametersSeconds::MakeTransform)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: looping is the clip's LOOP flag instead of being inferred from
// the section length; no time warp or clip rate scale; reverse mirrors inside
// the used part of the clip, so the result stays inside the clip.

#include "ages/epic/ages_cine_epic.h"

#include <math.h>

extern "C" double ages_cine_epic_clip_time(const ages_cine_clip_desc* clip, int32_t section_start, int32_t section_end,
                                           ages_cine_rate tick_rate, double time)
{
    (void)section_end;
    const double length = clip->duration_seconds;
    if (!(length > 0.0)) return 0.0;

    const double seconds_per_tick = double(tick_rate.den) / double(tick_rate.num);
    const double start = clip->start_offset_ticks * seconds_per_tick;
    const double duration = length - clip->end_offset_ticks * seconds_per_tick - start;
    if (!(duration > 0.0)) return start;

    // Seconds past the first used frame of the clip.
    double position = (time - section_start) * clip->play_rate * seconds_per_tick +
                      clip->first_loop_offset_ticks * seconds_per_tick;
    if (clip->flags & AGES_CINE_CLIP_LOOP) position -= floor(position / duration) * duration;
    else position = position < 0.0 ? 0.0 : (position > duration ? duration : position);

    if (clip->flags & AGES_CINE_CLIP_REVERSE) position = duration - position;
    return start + position;
}
