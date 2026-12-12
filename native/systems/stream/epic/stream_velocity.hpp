// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/WorldPartitionSubsystem.h,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Streaming source velocity (weighted moving average with resets).
// Changes: float; an explicit "seen" flag marks a new source (not a time of zero);
// the teleport distance and gap limit come from the world config; a source the
// host flags as teleported is reset by the caller.
#ifndef AGES_STREAM_EPIC_STREAM_VELOCITY_HPP
#define AGES_STREAM_EPIC_STREAM_VELOCITY_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

struct VelocityState {
    ages_vec3 last_position;
    ages_vec3 average;  // units per second
    double last_time;
    uint32_t seen;
};

ages_vec3 average_velocity(VelocityState* state, ages_vec3 position, double time, float teleport_distance,
                           float max_delta_seconds);

}  // namespace stream
}  // namespace ages

#endif
