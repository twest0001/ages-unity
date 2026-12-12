// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/RetargetOpUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: float; the state is plain data that can be saved; rotations go through
// rotation vectors (twice the quaternion logarithm).

#ifndef AGES_EPIC_RETARGET_ONE_EURO_HPP
#define AGES_EPIC_RETARGET_ONE_EURO_HPP

#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

struct OneEuroParams {
    float responsiveness;
    float cutoff_hz;
    float velocity_cutoff_hz;
};

// All-zero state is "not started".
struct OneEuroScalar {
    float value, raw, derivative;
    uint32_t started;
};

struct OneEuroRotation {
    ages_quat filtered, raw;
    ages_vec3 half_velocity;
    uint32_t started;
};

inline float one_euro_dt(float dt) { return anim::clampf(dt, 1.0f / 240.0f, 1.0f / 15.0f); }
// The filter weight of a cutoff frequency, limited to the frame's Nyquist rate.
inline float one_euro_cutoff(float hz, float dt) { return anim::minf(hz, 0.5f / dt); }
inline float one_euro_alpha(float dt, float hz)
{
    const float omega = 2.0f * anim::kPi * hz * dt;
    return omega / (1.0f + omega);
}

inline float one_euro_update(OneEuroScalar& s, float value, float dt, const OneEuroParams& p)
{
    if (!s.started) s = {value, value, 0.0f, 1};
    const float step = one_euro_dt(dt);
    const float derivative = (value - s.raw) / step;
    s.raw = value;
    s.derivative = anim::lerpf(s.derivative, derivative,
                               one_euro_alpha(step, one_euro_cutoff(p.velocity_cutoff_hz, step)));
    const float cutoff = one_euro_cutoff(p.cutoff_hz, step) + p.responsiveness * anim::absf(s.derivative);
    s.value = anim::lerpf(s.value, value, one_euro_alpha(step, cutoff));
    return s.value;
}

inline ages_quat one_euro_update(OneEuroRotation& s, ages_quat target, float dt, const OneEuroParams& p)
{
    if (!s.started) {
        s = {target, target, ages_vec3{}, 1};
        return target;
    }
    const float step = one_euro_dt(dt);
    const ages_vec3 moved =
        anim::quat_to_rotation_vector(anim::quat_closest(target * anim::quat_inverse(s.raw), anim::quat_identity())) *
        0.5f;
    s.raw = target;
    const float velocity_alpha = one_euro_alpha(step, one_euro_cutoff(p.velocity_cutoff_hz, step));
    s.half_velocity = dmath::lerp(s.half_velocity, moved * (1.0f / step), velocity_alpha);

    const float speed = 2.0f * dmath::length(s.half_velocity);
    const float cutoff = one_euro_cutoff(p.cutoff_hz, step) + p.responsiveness * speed;
    const ages_vec3 error = anim::quat_to_rotation_vector(
        anim::quat_closest(target * anim::quat_inverse(s.filtered), anim::quat_identity()));
    s.filtered = anim::quat_normalize(anim::quat_from_rotation_vector(error * one_euro_alpha(step, cutoff)) *
                                      s.filtered);
    return s.filtered;
}

}  // namespace rt
}  // namespace retarget
}  // namespace ages

#endif
