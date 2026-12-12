// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Component-level maths the ported code needs. Component access lives here so that
// epic/ code never reads x/y/z itself (docs/systems/animation/DESIGN.md section 8).
#ifndef AGES_RETARGET_UTIL_HPP
#define AGES_RETARGET_UTIL_HPP

#include "ages/animcore/space.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace retarget {

using anim::Space;
using anim::Transform;
using namespace anim::ops;

// Pure (w = 0) quaternion from a rotation vector, and the linear quaternion ops
// used by infinitesimal-rotation updates.
inline ages_quat quat_pure(ages_vec3 v) { return ages_quat{v.x, v.y, v.z, 0.0f}; }
inline ages_quat quat_scale(ages_quat q, float s) { return ages_quat{q.x * s, q.y * s, q.z * s, q.w * s}; }
inline ages_quat quat_add(ages_quat a, ages_quat b)
{
    return ages_quat{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
inline float quat_size(ages_quat q) { return dmath::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); }
inline ages_vec3 quat_vector(ages_quat q) { return ages_vec3{q.x, q.y, q.z}; }

// +1 when cross products come out as in a space where right = cross(up, forward).
inline float handedness_sign(const Space& space)
{
    return dmath::dot(dmath::cross(space.up(), space.forward()), space.right()) < 0.0f ? -1.0f : 1.0f;
}

// A MODEL-space rotation expressed with x = forward, y = right, z = up, and back.
// Rotation axes are pseudovectors, hence the handedness sign.
inline ages_quat to_forward_right_up(const Space& space, ages_quat q)
{
    const float s = handedness_sign(space);
    const ages_vec3 v = quat_vector(q);
    return ages_quat{s * dmath::dot(v, space.forward()), s * dmath::dot(v, space.right()),
                     s * dmath::dot(v, space.up()), q.w};
}
inline ages_quat from_forward_right_up(const Space& space, ages_quat q)
{
    const float s = handedness_sign(space);
    const ages_vec3 v = (space.forward() * q.x + space.right() * q.y + space.up() * q.z) * s;
    return ages_quat{v.x, v.y, v.z, q.w};
}

// Scale a vector separately along the host's right/up/forward (AGES_AXIS_* order).
inline ages_vec3 scale_space_axes(const Space& space, ages_vec3 v, const float scale[3])
{
    return space.from_components(space.component(v, AGES_AXIS_RIGHT) * scale[AGES_AXIS_RIGHT],
                                 space.component(v, AGES_AXIS_UP) * scale[AGES_AXIS_UP],
                                 space.component(v, AGES_AXIS_FORWARD) * scale[AGES_AXIS_FORWARD]);
}

// The unit vector of an AGES_BONE_AXIS_* in a bone with this rotation; zero for NONE.
inline ages_vec3 bone_axis(ages_quat rotation, int32_t axis)
{
    ages_vec3 v = {};
    switch (axis) {
    case AGES_BONE_AXIS_X: v.x = 1.0f; break;
    case AGES_BONE_AXIS_Y: v.y = 1.0f; break;
    case AGES_BONE_AXIS_Z: v.z = 1.0f; break;
    case AGES_BONE_AXIS_NEG_X: v.x = -1.0f; break;
    case AGES_BONE_AXIS_NEG_Y: v.y = -1.0f; break;
    case AGES_BONE_AXIS_NEG_Z: v.z = -1.0f; break;
    default: return v;
    }
    return rotation * v;
}

inline bool nearly_equal(ages_vec3 a, ages_vec3 b, float tolerance)
{
    return anim::absf(a.x - b.x) <= tolerance && anim::absf(a.y - b.y) <= tolerance &&
           anim::absf(a.z - b.z) <= tolerance;
}
inline bool nearly_zero(ages_vec3 v, float tolerance) { return nearly_equal(v, ages_vec3{}, tolerance); }
// Equal rotations (q and -q are the same rotation).
inline bool nearly_same_rotation(ages_quat a, ages_quat b, float tolerance)
{
    return anim::absf(anim::absf(anim::quat_dot(a, b)) - 1.0f) <= tolerance;
}
inline ages_vec3 clamp_length(ages_vec3 v, float max_length)
{
    const float l = dmath::length(v);
    return l > max_length && l > 0.0f ? v * (max_length / l) : v;
}

// The angle that turns `from` onto `to` about the unit axis, in (-pi, pi], in the
// sense of the rotation quaternion about that axis.
inline float signed_angle(ages_vec3 from, ages_vec3 to, ages_vec3 axis)
{
    return dmath::atan2(dmath::dot(dmath::cross(from, to), axis), dmath::dot(from, to));
}

// Exact step of a critically damped spring (angular frequency omega) toward target.
inline ages_vec3 critically_damped_spring(ages_vec3 current, ages_vec3 target, ages_vec3* velocity, float omega,
                                          float dt)
{
    const float decay = anim::det_exp(-omega * dt);
    const ages_vec3 offset = current - target;
    const ages_vec3 step = (*velocity + offset * omega) * dt;
    *velocity = (*velocity - step * omega) * decay;
    return target + (offset + step) * decay;
}

// Edit distance between two names of at most 255 bytes, ignoring ASCII case.
inline uint32_t name_distance(const char* a, const char* b)
{
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
    uint16_t row[256];
    uint32_t nb = 0;
    while (nb < 255 && b[nb]) ++nb;
    for (uint32_t j = 0; j <= nb; ++j) row[j] = uint16_t(j);
    for (uint32_t i = 1; i <= 255 && a[i - 1]; ++i) {
        uint16_t diagonal = row[0];
        row[0] = uint16_t(i);
        for (uint32_t j = 1; j <= nb; ++j) {
            const uint16_t above = row[j];
            uint16_t best = uint16_t(diagonal + (lower(a[i - 1]) == lower(b[j - 1]) ? 0 : 1));
            if (uint16_t(above + 1) < best) best = uint16_t(above + 1);
            if (uint16_t(row[j - 1] + 1) < best) best = uint16_t(row[j - 1] + 1);
            row[j] = best;
            diagonal = above;
        }
    }
    return row[nb];
}
// 1 for equal names, falling with the edit distance relative to both lengths.
inline float name_similarity(const char* a, const char* b)
{
    uint32_t total = 0;
    for (const char* p = a; *p && total < 255; ++p) ++total;
    for (const char* p = b; *p && total < 510; ++p) ++total;
    return 1.0f - float(name_distance(a, b)) / float(total ? total : 1);
}

inline bool finite_vec(ages_vec3 v) { return anim::finitef(v.x) && anim::finitef(v.y) && anim::finitef(v.z); }
inline bool finite_quat(ages_quat q)
{
    return anim::finitef(q.x) && anim::finitef(q.y) && anim::finitef(q.z) && anim::finitef(q.w);
}

}  // namespace retarget
}  // namespace ages

#endif
