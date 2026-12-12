// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetIndexer.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetSampler.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_Phase.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDerivedData.cpp (valid ranges, deviation, weights)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Build path of a search database: which times of a clip become poses, their
// feature vectors and the per-dimension weights.
#ifndef AGES_MOTION_EPIC_MM_BUILD_INDEXER_HPP
#define AGES_MOTION_EPIC_MM_BUILD_INDEXER_HPP

#include <stdint.h>

#include "../../../src/mm_blob.hpp"
#include "../mirror.hpp"
#include "ages/animcore/clip.hpp"
#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/space.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace motion {
namespace mm {

struct TimeRange {
    float min, max;
};

// The parts of a clip an entry offers for indexing: its sampling range, without
// the tail of a clip that does not loop and without excluded windows.
ages_result valid_ranges(const anim::ClipView& clip, const ages_mm_db_entry& entry, bool looping,
                         Array<TimeRange>* out);

struct IndexContext {
    Host host;
    const anim::Space* space;
    const anim::SkeletonView* skeleton;
    const Channel* channels;
    uint32_t channel_count;
    uint32_t dims;
    float sample_rate;
    float base_cost_bias;
    float looping_cost_bias;
};

// Fills values[range.pose_count * dims] and meta[range.pose_count] (without
// meta.range). `mirror` is null for an unmirrored range.
ages_result index_range(const IndexContext& ctx, const anim::ClipView& clip, const Mirror* mirror,
                        const Range& range, float* values, PoseMeta* meta);

// Per-dimension weights: sqrt(weight) over the mean deviation of the channel.
ages_result preprocess_weights(Host host, const anim::Space& space, const Channel* channels,
                               uint32_t channel_count, int32_t preprocessor, const float* values,
                               uint32_t pose_count, uint32_t dims, float* weights_sqrt);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
