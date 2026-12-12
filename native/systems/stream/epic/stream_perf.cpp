// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeHash.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeSpatialHash.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See stream_perf.hpp for the changes.
#include "epic/stream_perf.hpp"

namespace ages {
namespace stream {

float streaming_ratio(float center_distance, float half_size, float loading_range, bool inside)
{
    float ratio = loading_range > 0.0f ? (center_distance - half_size) / loading_range : 0.0f;
    if (inside && ratio > 0.0f) ratio = 0.0f;
    return ratio;
}

int32_t perf_class(float ratio, float threshold, float warning_factor)
{
    if (ratio <= 0.0f) return AGES_STREAM_PERF_IMMEDIATE;
    if (ratio < threshold) return AGES_STREAM_PERF_CRITICAL;
    if (ratio < threshold * warning_factor) return AGES_STREAM_PERF_SLOW;
    return AGES_STREAM_PERF_GOOD;
}

int32_t cell_performance(const PerfThresholds& t, float slow_ratio, bool blocking, float block_ratio,
                         bool* out_should_block)
{
    const int32_t blocking_class =
        blocking ? perf_class(block_ratio, t.block_ratio, t.block_warning_factor) : AGES_STREAM_PERF_GOOD;
    const int32_t other_class = perf_class(slow_ratio, t.slow_ratio, t.slow_warning_factor);
    if (blocking_class >= other_class) {
        *out_should_block = blocking_class >= AGES_STREAM_PERF_CRITICAL;
        return blocking_class;
    }
    *out_should_block = false;
    return other_class;
}

}  // namespace stream
}  // namespace ages
