// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/HLOD/HLODRuntimeSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See proxy_visibility.hpp for the changes.
#include "epic/proxy_visibility.hpp"

namespace ages {
namespace stream {

bool prepare_to_warmup(WarmupState* state, uint32_t frame, uint32_t warmup_frames)
{
    // Trigger warmup on the first request, or if it was not requested last frame.
    const bool reset =
        state->last_requested_frame == kNeverRequested || state->last_requested_frame + 1 < frame;
    if (reset) state->calls_until_ready = warmup_frames;
    else if (state->last_requested_frame != frame && state->calls_until_ready != 0) --state->calls_until_ready;
    state->last_requested_frame = frame;
    return state->calls_until_ready != 0;
}

}  // namespace stream
}  // namespace ages
