// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDatabase.cpp (search),
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchIndex.cpp (cost and filters)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The cheapest pose of a database for one query.
#ifndef AGES_MOTION_EPIC_MM_SEARCH_HPP
#define AGES_MOTION_EPIC_MM_SEARCH_HPP

#include <stdint.h>

#include "../../src/mm_blob.hpp"

namespace ages {
namespace motion {
namespace mm {

// UE's tolerance of the crossed-legs filter.
constexpr float kCrossedLegsTolerance = 0.3f;

struct SearchFilter {
    // True if `pose` must not be picked (continuity rules, tags); may be null.
    bool (*excluded)(void* user, uint32_t pose, const Range& range);
    void* user;
};

struct SearchBest {
    int32_t pose = -1;
    float cost = 3.4e38f;
};

// A short list of the cheapest poses, ascending, for debugging.
struct SearchCandidate {
    uint32_t pose;
    float cost;
};
struct CandidateList {
    SearchCandidate* items;
    uint32_t capacity;
    uint32_t size;
    void offer(uint32_t pose, float cost);
};

struct SearchRequest {
    const DatabaseView* db;
    const Channel* channels;  // of the database's schema
    uint32_t channel_count;
    const float* query;  // [dims], unweighted
    SearchFilter filter;
    Neighbor* neighbors;   // [query_neighbors] scratch (trees only)
    float* projected;      // [pca_components + dims] scratch (PCA/KD only)
    CandidateList* candidates;  // may be null
};

// Weighted squared distance plus the pose's addend.
float pose_cost(const DatabaseView& db, const float* query, uint32_t pose);

// True if the crossed-legs channels allow `pose` for `query`.
bool pose_allowed_by_channels(const DatabaseView& db, const Channel* channels, uint32_t channel_count,
                              const float* query, uint32_t pose);

// Lowers `best` if the database holds a cheaper pose; ties keep the lower pose
// index. Returns true if `best` changed.
bool search_database(const SearchRequest& request, SearchBest* best);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
