// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeHash.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionRuntimeSpatialHash.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Streaming performance classes and their constants.
// Changes: the ratios and factors come from the world config; classes are the
// public AGES_STREAM_PERF_* values. The streaming ratio is
// (distance to the cell centre - half the cell) / grid loading range, and 0 or
// less when the source is inside the cell, in place of the distance to the content
// over the shape radius.
#ifndef AGES_STREAM_EPIC_STREAM_PERF_HPP
#define AGES_STREAM_EPIC_STREAM_PERF_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

constexpr float kSlowStreamingRatio = 0.25f;
constexpr float kSlowStreamingWarningFactor = 2.0f;
constexpr float kBlockOnSlowStreamingRatio = 0.25f;
constexpr float kBlockOnSlowStreamingWarningFactor = 2.0f;

struct PerfThresholds {
    float slow_ratio = kSlowStreamingRatio;
    float slow_warning_factor = kSlowStreamingWarningFactor;
    float block_ratio = kBlockOnSlowStreamingRatio;
    float block_warning_factor = kBlockOnSlowStreamingWarningFactor;
};

float streaming_ratio(float center_distance, float half_size, float loading_range, bool inside);

// Good, Slow, Critical or Immediate for one ratio.
int32_t perf_class(float ratio, float threshold, float warning_factor);

// The class of one wanted-but-not-visible cell. `blocking`: the cell blocks on
// slow loading and a blocking source asked for it, with ratio block_ratio.
int32_t cell_performance(const PerfThresholds& t, float slow_ratio, bool blocking, float block_ratio,
                         bool* out_should_block);

}  // namespace stream
}  // namespace ages

#endif
