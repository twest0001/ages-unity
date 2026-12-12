// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchLibrary.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchContext.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchHistory.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDatabase.cpp (non-selectable poses),
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_Trajectory.cpp (speed ratio)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The rules of one motion-matching update: the query, which poses may not be
// picked, and the play rate.
#ifndef AGES_MOTION_EPIC_MM_UPDATE_HPP
#define AGES_MOTION_EPIC_MM_UPDATE_HPP

#include <stdint.h>

#include "features.hpp"

namespace ages {
namespace motion {
namespace mm {

// Query vector of `schema`. Channels that ask for the continuing pose copy it
// from `continuing` when that is not null; trajectory channels always read
// `trajectory`, the others `pose`.
void build_query(const SchemaView& schema, const anim::Space& space, const float* continuing,
                 const FeatureSampler& trajectory, const FeatureSampler& pose, float* query);

// Poses picked recently, which are not picked again for a while.
constexpr uint32_t kHistorySize = 64;
struct Picked {
    uint32_t database;
    uint32_t pose;
    float age;
};
struct PickedHistory {
    Picked items[kHistorySize];
    uint32_t count;
    // Ages every entry by dt, forgets those older than `keep`, notes `pose`.
    void update(uint32_t database, int32_t pose, float dt, float keep);
    bool contains(uint32_t database, uint32_t pose) const;
};

// What a search of one database must skip.
struct Selectability {
    const DatabaseView* db;
    uint32_t database;  // index in the character's list
    const PickedHistory* history;
    // The playing pose, when it is in this database (else pose < 0).
    int32_t continuing_pose;
    uint32_t continuing_entry;
    float sample_rate;
    float jump_min, jump_max;  // s around the playing pose
    uint32_t tag;              // 0 = any
};
bool pose_excluded(void* user /* Selectability */, uint32_t pose, const Range& range);

// Query speed over pose speed along the trajectory, 1 if either is unknown.
float estimated_speed_ratio(const SchemaView& schema, const float* query, const float* pose);

}  // namespace mm
}  // namespace motion
}  // namespace ages

#endif
