// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/WorldPartitionSubsystem.h,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See stream_velocity.hpp for the changes.
#include "epic/stream_velocity.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace stream {

namespace dm = ages::dmath;

ages_vec3 average_velocity(VelocityState* state, ages_vec3 position, double time, float teleport_distance,
                           float max_delta_seconds)
{
    const bool new_source = state->seen == 0;
    const double delta = new_source ? 1.0 : time - state->last_time;

    if (!(delta > 0.0)) {
        state->average = dm::v3(0, 0, 0);
        return state->average;
    }
    state->last_time = time;
    state->seen = 1;

    const ages_vec3 movement = new_source ? dm::v3(0, 0, 0) : dm::sub(position, state->last_position);
    const float inv_delta = float(1.0 / delta);
    const ages_vec3 velocity = dm::scale(movement, inv_delta);
    state->last_position = position;

    const float distance = dm::length(movement);
    if (new_source || !(distance <= teleport_distance) || delta > double(max_delta_seconds)) {
        state->average = dm::v3(0, 0, 0);
    } else {
        // Weighted moving average series.
        double w = delta * 100.0;
        const float weight = float(w < 0.0 ? 0.0 : w > 1.0 ? 1.0 : w);
        state->average = dm::add(dm::scale(state->average, 1.0f - weight), dm::scale(velocity, weight));
    }
    return state->average;
}

}  // namespace stream
}  // namespace ages
