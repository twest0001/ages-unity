// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchSchema.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Trajectory,Pose,Group,Padding,Position,Velocity,Heading,Phase,Curve,Distance,FilterCrashingLegs}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "schema.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mm {

namespace {

constexpr uint32_t kMaxBonesPerPose = 64;
constexpr uint32_t kMaxTrajectorySamples = 64;
constexpr float kMaxOffset = 60.0f;

struct Builder {
    const ages_mm_schema_desc& desc;
    const anim::SkeletonView& skeleton;
    const anim::Space& space;
    Array<Channel>& out;
    uint32_t dims;

    bool bone_ok(int32_t bone) const
    {
        return bone >= AGES_ANIM_NO_BONE && bone < int32_t(skeleton.bone_count);
    }

    // A heading axis in the sampled bone's own frame.
    ages_vec3 axis(int32_t bone_axis) const
    {
        const float sign = bone_axis >= AGES_BONE_AXIS_NEG_X ? -1.0f : 1.0f;
        switch (bone_axis) {
            case AGES_BONE_AXIS_X:
            case AGES_BONE_AXIS_NEG_X: return ages_vec3{sign, 0.0f, 0.0f};
            case AGES_BONE_AXIS_Y:
            case AGES_BONE_AXIS_NEG_Y: return ages_vec3{0.0f, sign, 0.0f};
            case AGES_BONE_AXIS_Z:
            case AGES_BONE_AXIS_NEG_Z: return ages_vec3{0.0f, 0.0f, sign};
            default: return space.forward();
        }
    }

    Channel blank(const ages_mm_channel_desc& d, float weight, uint32_t top) const
    {
        Channel c = {};
        c.bone = AGES_ANIM_NO_BONE;
        c.origin_bone = AGES_ANIM_NO_BONE;
        c.bone2 = AGES_ANIM_NO_BONE;
        c.bone3 = AGES_ANIM_NO_BONE;
        c.input_query_pose = d.input_query_pose;
        c.weight = weight;
        c.top_channel = top;
        c.axis = space.forward();
        return c;
    }

    ages_result push(Channel c)
    {
        switch (c.kind) {
            case AGES_MM_CH_POSITION:
            case AGES_MM_CH_VELOCITY:
                c.cardinality = stripped_cardinality(c.stripping);
                if (!(c.flags & kChannelNormalize)) c.flags |= kChannelLength;
                break;
            case AGES_MM_CH_HEADING: c.cardinality = stripped_cardinality(c.stripping); break;
            case AGES_MM_CH_PHASE: c.cardinality = 2; break;
            case AGES_MM_CH_DISTANCE:
                c.cardinality = 1;
                c.flags |= kChannelLength;
                break;
            case AGES_MM_CH_PADDING: break;  // set by the caller
            default: c.cardinality = 1; break;
        }
        c.data_offset = dims;
        if (c.cardinality == 0 || c.cardinality > kMaxDims - dims || out.size() >= kMaxChannels)
            return AGES_ERR_INVALID_ARG;
        dims += c.cardinality;
        return out.push(c) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }

    ages_result trajectory(const ages_mm_channel_desc& d, float weight, uint32_t top)
    {
        if (!d.samples || d.count == 0 || d.count > kMaxTrajectorySamples) return AGES_ERR_INVALID_ARG;
        for (uint32_t i = 0; i < d.count; ++i) {
            const ages_mm_traj_sample& s = d.samples[i];
            if (!(__builtin_fabsf(s.offset) <= kMaxOffset) || !(s.weight >= 0.0f) || !(s.weight < 1.0e9f))
                return AGES_ERR_INVALID_ARG;
            Channel base = blank(d, weight * s.weight, top);
            base.flags = kChannelTrajectory;
            base.sample_time_offset = s.offset;
            struct Kind {
                uint32_t full, horizontal;
                int32_t kind;
                uint32_t flags;
            };
            const Kind kinds[] = {
                {AGES_MM_TRAJ_POSITION, AGES_MM_TRAJ_POSITION_HORIZONTAL, AGES_MM_CH_POSITION, 0},
                {AGES_MM_TRAJ_VELOCITY, AGES_MM_TRAJ_VELOCITY_HORIZONTAL, AGES_MM_CH_VELOCITY, 0},
                {AGES_MM_TRAJ_VELOCITY_DIRECTION, AGES_MM_TRAJ_VELOCITY_DIR_HORIZONTAL, AGES_MM_CH_VELOCITY,
                 kChannelNormalize},
                {AGES_MM_TRAJ_FACING, AGES_MM_TRAJ_FACING_HORIZONTAL, AGES_MM_CH_HEADING, 0},
            };
            for (const Kind& k : kinds) {
                if (!(s.features & (k.full | k.horizontal))) continue;
                Channel c = base;
                c.kind = k.kind;
                c.flags |= k.flags;
                c.stripping = (s.features & k.horizontal) ? AGES_MM_STRIP_VERTICAL : AGES_MM_STRIP_NONE;
                const ages_result r = push(c);
                if (r != AGES_OK) return r;
            }
        }
        return AGES_OK;
    }

    ages_result pose(const ages_mm_channel_desc& d, float weight, uint32_t top)
    {
        if (!d.bones || d.count == 0 || d.count > kMaxBonesPerPose) return AGES_ERR_INVALID_ARG;
        for (uint32_t i = 0; i < d.count; ++i) {
            const ages_mm_bone& b = d.bones[i];
            if (!bone_ok(b.bone) || !(b.weight >= 0.0f) || !(b.weight < 1.0e9f)) return AGES_ERR_INVALID_ARG;
            Channel base = blank(d, weight * b.weight, top);
            base.bone = b.bone;
            ages_result r = AGES_OK;
            if (b.features & AGES_MM_BONE_POSITION) {
                Channel c = base;
                c.kind = AGES_MM_CH_POSITION;
                r = push(c);
            }
            if (r == AGES_OK && (b.features & AGES_MM_BONE_ROTATION)) {
                // Two axes pin down the rotation.
                const ages_vec3 axes[] = {space.forward(), space.right()};
                for (const ages_vec3& a : axes) {
                    Channel c = base;
                    c.kind = AGES_MM_CH_HEADING;
                    c.axis = a;
                    if (r == AGES_OK) r = push(c);
                }
            }
            if (r == AGES_OK && (b.features & AGES_MM_BONE_VELOCITY)) {
                Channel c = base;
                c.kind = AGES_MM_CH_VELOCITY;
                c.flags = kChannelCharacterSpace;
                r = push(c);
            }
            if (r == AGES_OK && (b.features & AGES_MM_BONE_PHASE)) {
                Channel c = base;
                c.kind = AGES_MM_CH_PHASE;
                r = push(c);
            }
            if (r != AGES_OK) return r;
        }
        return AGES_OK;
    }

    // The thigh of a foot: two bones up, or one on a short chain.
    int32_t thigh(int32_t foot) const
    {
        const int32_t calf = skeleton.parents[foot];
        if (calf < 0) return foot;
        return skeleton.parents[calf] >= 0 ? skeleton.parents[calf] : calf;
    }

    ages_result channel(uint32_t index, float parent_weight, uint32_t top)
    {
        const ages_mm_channel_desc& d = desc.channels[index];
        if (!(d.weight >= 0.0f) || !(d.weight < 1.0e9f)) return AGES_ERR_INVALID_ARG;
        if (d.stripping < AGES_MM_STRIP_NONE || d.stripping > AGES_MM_STRIP_VERTICAL)
            return AGES_ERR_INVALID_ARG;
        if (d.input_query_pose < AGES_MM_QUERY_CHARACTER_POSE ||
            d.input_query_pose > AGES_MM_QUERY_CONTINUING_INTERP)
            return AGES_ERR_INVALID_ARG;
        if (!(__builtin_fabsf(d.sample_time_offset) <= kMaxOffset) ||
            !(__builtin_fabsf(d.origin_time_offset) <= kMaxOffset))
            return AGES_ERR_INVALID_ARG;
        const float weight = parent_weight * d.weight;
        switch (d.kind) {
            case AGES_MM_CH_GROUP:
                // Children come after their group, so this cannot recurse forever.
                for (uint32_t i = index + 1; i < desc.channel_count; ++i) {
                    if (desc.channels[i].parent != int32_t(index)) continue;
                    const ages_result r = channel(i, weight, top);
                    if (r != AGES_OK) return r;
                }
                return AGES_OK;
            case AGES_MM_CH_TRAJECTORY: return trajectory(d, weight, top);
            case AGES_MM_CH_POSE: return pose(d, weight, top);
            default: break;
        }
        if (!bone_ok(d.bone) || !bone_ok(d.origin_bone)) return AGES_ERR_INVALID_ARG;
        Channel c = blank(d, weight, top);
        c.kind = d.kind;
        c.stripping = d.stripping;
        c.bone = d.bone;
        c.origin_bone = d.origin_bone;
        c.sample_time_offset = d.sample_time_offset;
        c.origin_time_offset = d.origin_time_offset;
        switch (d.kind) {
            case AGES_MM_CH_POSITION:
            case AGES_MM_CH_VELOCITY:
                if (d.flags & AGES_MM_CHANNEL_NORMALIZE) c.flags = kChannelNormalize;
                if (d.kind == AGES_MM_CH_VELOCITY) c.flags |= kChannelCharacterSpace;
                break;
            case AGES_MM_CH_HEADING:
                if (d.heading_axis < AGES_BONE_AXIS_NONE || d.heading_axis > AGES_BONE_AXIS_NEG_Z)
                    return AGES_ERR_INVALID_ARG;
                c.axis = axis(d.heading_axis);
                break;
            case AGES_MM_CH_CURVE:
                if (!d.name_id) return AGES_ERR_INVALID_ARG;
                c.name_id = d.name_id;
                break;
            case AGES_MM_CH_DISTANCE: c.name_id = d.name_id; break;
            case AGES_MM_CH_PHASE: break;
            case AGES_MM_CH_PADDING:
                if (d.count == 0 || d.count > kMaxDims) return AGES_ERR_INVALID_ARG;
                c.cardinality = d.count;
                c.weight = 0.0f;
                break;
            case AGES_MM_CH_FILTER_CROSSED_LEGS:
                // bone and origin_bone are the left and right foot.
                if (d.bone < 0 || d.origin_bone < 0) return AGES_ERR_INVALID_ARG;
                c.bone2 = thigh(d.bone);
                c.bone3 = thigh(d.origin_bone);
                break;
            default: return AGES_ERR_INVALID_ARG;
        }
        return push(c);
    }
};

}  // namespace

ages_result flatten_channels(const ages_mm_schema_desc& desc, const anim::SkeletonView& skeleton,
                             const anim::Space& space, Array<Channel>* out, uint32_t* dims)
{
    if (!desc.channels || desc.channel_count == 0 || desc.channel_count > kMaxChannels)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc.channel_count; ++i) {
        const int32_t p = desc.channels[i].parent;
        if (p < -1 || p >= int32_t(i) || (p >= 0 && desc.channels[p].kind != AGES_MM_CH_GROUP))
            return AGES_ERR_INVALID_ARG;
    }
    Builder b = {desc, skeleton, space, *out, 0};
    uint32_t top = 0;
    for (uint32_t i = 0; i < desc.channel_count; ++i) {
        if (desc.channels[i].parent != -1) continue;
        const ages_result r = b.channel(i, 1.0f, top++);
        if (r != AGES_OK) return r;
    }
    if (b.dims == 0) return AGES_ERR_INVALID_ARG;
    *dims = b.dims;
    return AGES_OK;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
