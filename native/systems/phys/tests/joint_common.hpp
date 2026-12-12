// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Helpers for the joint acceptance tests: they drive the plugin through its public
// table only, in a metre, Y-up space where an identity joint frame has twist along
// right (X), swing2 along up (Y) and swing1 along forward (Z).
#ifndef AGES_PHYS_TESTS_JOINT_COMMON_HPP
#define AGES_PHYS_TESTS_JOINT_COMMON_HPP

#include "solver_common.hpp"

namespace test {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;

inline ages_quat axis_angle(ages_vec3 axis, float radians)
{
    const float len = sqrtf(dot(axis, axis));
    const float s = sinf(radians * 0.5f) / len;
    return ages_quat{axis.x * s, axis.y * s, axis.z * s, cosf(radians * 0.5f)};
}

inline ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const auto cross = [](ages_vec3 a, ages_vec3 b) {
        return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    };
    const ages_vec3 t = mul(cross(u, v), 2);
    return add(add(v, mul(t, q.w)), cross(u, t));
}

// Radians between two orientations.
inline float angle_between(ages_quat a, ages_quat b)
{
    float d = fabsf(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    if (d > 1) d = 1;
    return 2 * acosf(d);
}

inline float distance(ages_vec3 a, ages_vec3 b)
{
    const ages_vec3 d = add(a, mul(b, -1));
    return sqrtf(dot(d, d));
}

// Everything locked, no drives, 5.9's defaults.
inline ages_phys_joint_desc joint_desc(ages_phys_body child, ages_phys_body parent)
{
    ages_phys_joint_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_PHYS_JOINT_DESC_VERSION;
    d.body0 = child;
    d.body1 = parent;
    d.frame0.rot = identity();
    d.frame0.scale = v3(1, 1, 1);
    d.frame1 = d.frame0;
    d.flags = AGES_PHYS_JOINT_LINEAR_SOLVER | AGES_PHYS_JOINT_MASS_CONDITIONING;
    for (int i = 0; i < 3; ++i) d.linear_motion[i] = d.angular_motion[i] = AGES_PHYS_MOTION_LOCKED;
    d.stiffness = 1;
    d.parent_inv_mass_scale = 1;
    d.angular_drive_position = identity();
    return d;
}

inline void free_angular(ages_phys_joint_desc& d)
{
    for (int i = 0; i < 3; ++i) d.angular_motion[i] = AGES_PHYS_MOTION_FREE;
}

inline ages_phys_joint make_joint(const Phys& p, ages_phys_world w, const ages_phys_joint_desc& d)
{
    ages_phys_joint j = {};
    CHECK_OK(p.api->joint_create(p.ctx, w, &d, &j));
    return j;
}

// A dynamic sphere of the given mass (kg) with optional AGES_PHYS_BODY_* flags.
inline ages_phys_body mass_body(const Phys& p, ages_phys_world w, ages_vec3 pos, float mass, float radius,
                                uint32_t flags = 0)
{
    const ages_phys_shape_desc s = p.sphere(radius);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, pos, &s, 1);
    d.flags = flags | AGES_PHYS_BODY_EXPLICIT_MASS;
    d.mass = mass;
    return p.create(w, d);
}

inline ages_phys_joint_state joint_state(const Phys& p, ages_phys_world w, ages_phys_joint j)
{
    ages_phys_joint_state s;
    CHECK_OK(p.api->joints_get_state(p.ctx, w, &j, 1, &s));
    return s;
}

// Events of one kind drained now.
inline int drain(const Phys& p, ages_phys_world w, int32_t kind)
{
    ages_phys_event events[64];
    uint32_t count = 0, remaining = 0;
    int found = 0;
    do {
        CHECK_OK(p.api->events_drain(p.ctx, w, events, 64, &count, &remaining));
        for (uint32_t i = 0; i < count; ++i) found += events[i].kind == kind;
    } while (remaining);
    return found;
}

}  // namespace test

#endif
