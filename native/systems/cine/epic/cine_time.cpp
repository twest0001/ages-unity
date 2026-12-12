// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieScene/Private/Sections/MovieSceneSectionTimingParameters.cpp
//   (FMovieSceneSectionTimingParametersFrames::MakeTransform), MovieScene/Private/Sections/MovieSceneSubSection.cpp,
//   MovieScene/Private/Variants/MovieSceneTimeWarpVariantPayloads.cpp (FMovieSceneTimeWarpLoop::LoopTime)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: the composed linear and loop transform written as one function;
// constant positive play rate only (no time warp, reverse or custom clocks).
// As in the original, sub-sequences are not clamped: the caller drops times
// outside the inner playback range.

#include "ages/epic/ages_cine_epic.h"

#include <math.h>

extern "C" double ages_cine_epic_inner_time(const ages_cine_epic_transform* t, double outer_time,
                                            int32_t* out_loop_index)
{
    const double start = t->inner_start + t->start_offset;
    double position = (outer_time - t->outer_start) * t->scale;
    int32_t loop_index = 0;
    if (t->loop) {
        const double duration = t->inner_end - start;
        position += t->first_loop_offset; // only a looping section has one
        if (duration > 0.0) {
            const double loops = floor(position / duration);
            position -= loops * duration;
            loop_index = static_cast<int32_t>(loops);
        }
    }
    if (out_loop_index) *out_loop_index = loop_index;
    return start + position;
}
