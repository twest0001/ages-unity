// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Position,Velocity,Heading,Trajectory,Pose,Curve,Distance,FilterCrashingLegs}.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureVectorHelper.cpp,
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchAssetIndexer.cpp (sample position/rotation/velocity)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "features.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace mm {

using anim::Space;
using anim::Transform;

namespace {

ages_vec3 sample_position(const Channel& c, const FeatureSampler& s, float time, float origin_time,
                          int32_t bone)
{
    const Transform root = s.bone(s.user, origin_time, AGES_ANIM_NO_BONE);
    const Transform sample = s.bone(s.user, time, bone);
    if (c.origin_bone == AGES_ANIM_NO_BONE) return root.inverse_transform_position(sample.t);
    const Transform origin = s.bone(s.user, origin_time, c.origin_bone);
    return root.inverse_transform_vector(dmath::sub(sample.t, origin.t));
}

// A horizontal direction as (right, forward), normalized.
struct Flat {
    float r, f;
};
Flat flat(const Space& space, ages_vec3 v, Flat fallback)
{
    const float r = space.component(v, AGES_AXIS_RIGHT), f = space.component(v, AGES_AXIS_FORWARD);
    const float length_sq = r * r + f * f;
    if (!(length_sq > 1.0e-8f)) return fallback;
    const float k = 1.0f / dmath::sqrt(length_sq);
    return Flat{r * k, f * k};
}

float crossed_legs(const Channel& c, const Space& space, const FeatureSampler& s, float time)
{
    const ages_vec3 left_foot = sample_position(c, s, time, time, c.bone);
    const ages_vec3 right_foot = sample_position(c, s, time, time, c.origin_bone);
    const ages_vec3 left_thigh = sample_position(c, s, time, time, c.bone2);
    const ages_vec3 right_thigh = sample_position(c, s, time, time, c.bone3);
    const Flat side = flat(space, dmath::sub(right_thigh, left_thigh), Flat{-1.0f, 0.0f});
    const Flat forward = Flat{-side.f, side.r};  // side turned a quarter from right to forward
    const Flat feet = flat(space, dmath::sub(right_foot, left_foot), Flat{-1.0f, 0.0f});
    return dmath::atan2(feet.r * forward.r + feet.f * forward.f, feet.r * side.r + feet.f * side.f) /
           3.14159265358979f;
}

}  // namespace

void encode_vector(float* out, ages_vec3 v, const Space& space, int32_t stripping, bool normalize)
{
    if (normalize) {
        if (stripping == AGES_MM_STRIP_VERTICAL) v = space.horizontal(v);
        if (stripping == AGES_MM_STRIP_HORIZONTAL) v = dmath::scale(space.up(), space.vertical(v));
        v = dmath::normalize(v);
    }
    switch (stripping) {
        case AGES_MM_STRIP_HORIZONTAL: out[0] = space.vertical(v); break;
        case AGES_MM_STRIP_VERTICAL:
            out[0] = space.component(v, AGES_AXIS_RIGHT);
            out[1] = space.component(v, AGES_AXIS_FORWARD);
            break;
        default:
            out[0] = space.component(v, AGES_AXIS_RIGHT);
            out[1] = space.vertical(v);
            out[2] = space.component(v, AGES_AXIS_FORWARD);
            break;
    }
}

void extract_feature(const Channel& c, const Space& space, const FeatureSampler& s, float* out)
{
    const float ts = c.sample_time_offset, to = c.origin_time_offset;
    const bool normalize = (c.flags & kChannelNormalize) != 0;
    // The crossed-legs filter reuses origin_bone as the second foot.
    switch (c.kind) {
        case AGES_MM_CH_POSITION:
            encode_vector(out, sample_position(c, s, ts, to, c.bone), space, c.stripping, normalize);
            break;
        case AGES_MM_CH_VELOCITY: {
            const float past_origin = (c.flags & kChannelCharacterSpace) ? to - kFiniteDelta : to;
            const ages_vec3 past = sample_position(c, s, ts - kFiniteDelta, past_origin, c.bone);
            const ages_vec3 present = sample_position(c, s, ts, to, c.bone);
            encode_vector(out, dmath::scale(dmath::sub(present, past), 1.0f / kFiniteDelta), space,
                          c.stripping, normalize);
            break;
        }
        case AGES_MM_CH_HEADING: {
            const Transform origin = s.bone(s.user, to, c.origin_bone);
            const Transform sample = s.bone(s.user, ts, c.bone);
            const ages_quat r = origin.inverse_transform_rotation(sample.q);
            encode_vector(out, dmath::quat_rotate(r, c.axis), space, c.stripping, true);
            break;
        }
        case AGES_MM_CH_CURVE: out[0] = s.curve(s.user, ts, c.name_id); break;
        case AGES_MM_CH_PHASE: s.phase(s.user, ts, c.bone, out); break;
        case AGES_MM_CH_DISTANCE:
            if (c.name_id)
                out[0] = s.event_distance(s.user, ts, c.name_id);
            else
                out[0] = dmath::length(sample_position(c, s, ts, to, c.bone));
            break;
        case AGES_MM_CH_FILTER_CROSSED_LEGS: out[0] = crossed_legs(c, space, s, ts); break;
        default:  // padding
            for (uint32_t i = 0; i < c.cardinality; ++i) out[i] = 0.0f;
            break;
    }
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
