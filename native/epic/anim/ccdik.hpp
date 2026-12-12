// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Private/CCDIK.cpp, Public/CCDIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_ANIM_CCDIK_HPP
#define AGES_EPIC_ANIM_CCDIK_HPP

#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {
namespace ik {

struct CcdLink {
    Transform transform;  // chain space
    Transform local;      // relative to the previous link
    float current_angle_delta = 0.0f;
};

// rotation_limits: radians per link, [count]; read even when limits are disabled
// (they cap the step angle).
inline bool ccd_update_link(CcdLink* chain, uint32_t count, uint32_t index, ages_vec3 target, bool enable_limit,
                            const float* rotation_limits)
{
    const uint32_t tip = count - 1;
    CcdLink& link = chain[index];
    const ages_vec3 tip_pos = chain[tip].transform.t;
    const ages_vec3 to_end = dmath::normalize(tip_pos - link.transform.t);
    const ages_vec3 to_target = dmath::normalize(target - link.transform.t);

    const float limit = rotation_limits[index];
    float angle = clampf(det_acos(dmath::dot(to_end, to_target)), -limit, limit);
    const bool can_rotate = absf(angle) > 1e-8f && (!enable_limit || limit > link.current_angle_delta);
    if (!can_rotate) return false;

    if (enable_limit) {
        if (limit < link.current_angle_delta + angle) {
            angle = limit - link.current_angle_delta;
            if (angle <= 1e-8f) return false;
        }
        link.current_angle_delta += angle;
    }

    ages_vec3 axis = dmath::cross(to_end, to_target);
    if (!(dmath::length_sq(axis) > 0.0f)) return false;
    axis = dmath::normalize(axis);
    link.transform.q = quat_normalize(dmath::quat_axis_angle(axis, angle) * link.transform.q);

    if (index > 0) link.local = link.transform.relative_to(chain[index - 1].transform);

    Transform parent = link.transform;
    for (uint32_t child = index + 1; child <= tip; ++child) {
        chain[child].transform = chain[child].local * parent;
        parent = chain[child].transform;
    }
    return true;
}

inline bool solve_ccd(CcdLink* chain, uint32_t count, ages_vec3 target, float precision, int32_t max_iterations,
                      bool start_from_tail, bool enable_limit, const float* rotation_limits)
{
    if (count < 2) return false;
    const uint32_t tip = count - 1;
    bool moved = false;
    bool local_updated = false;
    float distance = dmath::distance(target, chain[tip].transform.t);
    int32_t iteration = 0;
    while (distance > precision && iteration++ < max_iterations) {
        if (start_from_tail) {
            for (uint32_t i = tip - 1; i > 0; --i)
                local_updated |= ccd_update_link(chain, count, i, target, enable_limit, rotation_limits);
        } else {
            for (uint32_t i = 1; i < tip; ++i)
                local_updated |= ccd_update_link(chain, count, i, target, enable_limit, rotation_limits);
        }
        distance = dmath::distance(chain[tip].transform.t, target);
        moved |= local_updated;
        if (!local_updated) break;
    }
    return moved;
}

}  // namespace ik
}  // namespace anim
}  // namespace ages

#endif
