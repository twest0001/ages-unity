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

#include "update.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mm {

void build_query(const SchemaView& schema, const anim::Space& space, const float* continuing,
                 const FeatureSampler& trajectory, const FeatureSampler& pose, float* query)
{
    for (uint32_t i = 0; i < schema.head->channel_count; ++i) {
        const Channel& c = schema.channels[i];
        float* out = query + c.data_offset;
        const bool from_trajectory = (c.flags & kChannelTrajectory) != 0;
        if (!from_trajectory && continuing && c.input_query_pose != AGES_MM_QUERY_CHARACTER_POSE) {
            for (uint32_t d = 0; d < c.cardinality; ++d) out[d] = continuing[c.data_offset + d];
            continue;
        }
        extract_feature(c, space, from_trajectory ? trajectory : pose, out);
        for (uint32_t d = 0; d < c.cardinality; ++d)
            if (!(out[d] - out[d] == 0.0f)) out[d] = 0.0f;
    }
}

void PickedHistory::update(uint32_t database, int32_t pose, float dt, float keep)
{
    if (!(keep > 0.0f)) {
        count = 0;
        return;
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count; ++i) {
        Picked p = items[i];
        p.age += dt;
        const bool again = pose >= 0 && p.database == database && p.pose == uint32_t(pose);
        if (p.age <= keep && !again) items[kept++] = p;
    }
    count = kept;
    if (pose < 0) return;
    if (count == kHistorySize) {  // the oldest goes
        for (uint32_t i = 1; i < count; ++i) items[i - 1] = items[i];
        --count;
    }
    items[count++] = Picked{database, uint32_t(pose), 0.0f};
}

bool PickedHistory::contains(uint32_t database, uint32_t pose) const
{
    for (uint32_t i = 0; i < count; ++i)
        if (items[i].database == database && items[i].pose == pose) return true;
    return false;
}

namespace {

// floor and ceil of a bounded finite value; the shared library links no libm.
int64_t floor_int(float x)
{
    const int64_t i = int64_t(x);
    return float(i) > x ? i - 1 : i;
}
int64_t ceil_int(float x) { return -floor_int(-x); }

}  // namespace

bool pose_excluded(void* user, uint32_t pose, const Range& range)
{
    const Selectability& s = *static_cast<const Selectability*>(user);
    if (s.tag && s.db->entries[range.entry].tag != s.tag) return true;
    if (s.continuing_pose >= 0) {
        const Range& current = s.db->ranges[s.db->meta[s.continuing_pose].range];
        if (current.disable_reselection) {
            if (range.entry == current.entry) return true;
        } else if (s.jump_max > s.jump_min && s.db->meta[pose].range == s.db->meta[s.continuing_pose].range) {
            const int64_t first = s.continuing_pose + floor_int(s.jump_min * s.sample_rate);
            const int64_t last = s.continuing_pose + ceil_int(s.jump_max * s.sample_rate);
            const int64_t n = current.pose_count;
            if (current.looping) {
                // Is pose congruent to something in [first, last)?
                int64_t ahead = (int64_t(pose) - first) % n;
                if (ahead < 0) ahead += n;
                if (ahead < last - first) return true;
            } else if (int64_t(pose) >= first && int64_t(pose) < last) {
                return true;
            }
        }
    }
    return s.history && s.history->contains(s.database, pose);
}

float estimated_speed_ratio(const SchemaView& schema, const float* query, const float* pose)
{
    float wanted = 0.0f, have = 0.0f;
    for (uint32_t i = 0; i < schema.head->channel_count; ++i) {
        const Channel& c = schema.channels[i];
        if (c.kind != AGES_MM_CH_VELOCITY || !(c.flags & kChannelTrajectory) || (c.flags & kChannelNormalize))
            continue;
        float q = 0.0f, p = 0.0f;
        for (uint32_t d = 0; d < c.cardinality; ++d) {
            q += query[c.data_offset + d] * query[c.data_offset + d];
            p += pose[c.data_offset + d] * pose[c.data_offset + d];
        }
        wanted += dmath::sqrt(q);
        have += dmath::sqrt(p);
    }
    return have > 1.0e-4f ? wanted / have : 1.0f;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
