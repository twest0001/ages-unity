// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionStreamingPolicy.cpp,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The streaming policy over cell states: activation supersedes loading, what
// changes a cell needs, the low-performance skip and the load budget.
// Changes: pure functions over states in place of level streaming objects and
// cell sets; no server paths; a cell reaches Activated through Loaded (load, then
// activate) and deactivation is its own op; only activations are skipped on low
// performance.
#ifndef AGES_STREAM_EPIC_STREAM_POLICY_HPP
#define AGES_STREAM_EPIC_STREAM_POLICY_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

constexpr uint32_t kMaxLoadingCells = 4;

// Activation supersedes loading: the stronger target wins.
inline int32_t merge_target(int32_t a, int32_t b) { return a > b ? a : b; }

// The op that moves a cell from `current` toward `wanted` (AGES_STREAM_OP_*).
uint32_t policy_op(int32_t current, int32_t wanted);

// When streaming is falling behind, cells that cannot block wait.
inline bool skip_for_performance(bool low_performance, uint32_t op, bool cell_blocks_on_slow)
{
    return low_performance && op == AGES_STREAM_OP_ACTIVATE && !cell_blocks_on_slow;
}

// How many loads may start now. Always-loaded cells do not count; a blocking
// host or max_loading 0 lifts the limit.
class LoadBudget {
public:
    LoadBudget(uint32_t max_loading, uint32_t loading_now, bool blocking)
        : unlimited_(blocking || max_loading == 0),
          left_(max_loading > loading_now ? max_loading - loading_now : 0)
    {
    }
    bool take(bool always_loaded)
    {
        if (always_loaded || unlimited_) return true;
        if (left_ == 0) return false;
        --left_;
        return true;
    }

private:
    bool unlimited_;
    uint32_t left_;
};

}  // namespace stream
}  // namespace ages

#endif
