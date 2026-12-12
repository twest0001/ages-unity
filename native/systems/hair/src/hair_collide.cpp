// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Signed distance to the host's collider primitives. The contact response is the
// ported kernel (epic/hair_sim_contact.cpp).
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

using namespace ages::dmath;

namespace {
float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
float absf(float x) { return x < 0.0f ? -x : x; }

float from_axis_point(ages_vec3 p, ages_vec3 centre, float radius, ages_vec3* normal, ages_vec3* surface)
{
    const ages_vec3 d = sub(p, centre);
    const float l = length(d);
    *normal = l > 1e-6f ? scale(d, 1.0f / l) : v3(1.0f, 0.0f, 0.0f); // at the centre any direction
    *surface = add(centre, scale(*normal, radius));
    return l - radius;
}
} // namespace

float collider_distance(const LocalCollider& c, ages_vec3 p, ages_vec3* out_normal, ages_vec3* out_surface,
                        ages_vec3* out_velocity)
{
    float distance = 0.0f;
    ages_vec3 pivot = c.a;
    if (c.type == AGES_HAIR_COLLIDER_CAPSULE) {
        const ages_vec3 axis = sub(c.b, c.a);
        const float len_sq = length_sq(axis);
        const float t = len_sq > 1e-12f ? clampf(dot(sub(p, c.a), axis) / len_sq, 0.0f, 1.0f) : 0.0f;
        distance = from_axis_point(p, add(c.a, scale(axis, t)), c.radius, out_normal, out_surface);
        pivot = add(c.a, scale(axis, 0.5f));
    } else if (c.type == AGES_HAIR_COLLIDER_BOX) {
        const ages_vec3 local = quat_rotate(quat_conjugate(c.rot), sub(p, c.a));
        const float v[3] = {local.x, local.y, local.z};
        const float e[3] = {c.b.x, c.b.y, c.b.z};
        float q[3];
        bool inside = true;
        for (int i = 0; i < 3; ++i) {
            q[i] = clampf(v[i], -e[i], e[i]);
            if (q[i] != v[i]) inside = false;
        }
        if (inside) { // push out through the nearest face
            int axis = 0;
            for (int i = 1; i < 3; ++i) {
                if (e[i] - absf(v[i]) < e[axis] - absf(v[axis])) axis = i;
            }
            float n[3] = {0.0f, 0.0f, 0.0f};
            n[axis] = v[axis] < 0.0f ? -1.0f : 1.0f;
            q[axis] = n[axis] * e[axis];
            *out_normal = quat_rotate(c.rot, v3(n[0], n[1], n[2]));
            const ages_vec3 face = add(c.a, quat_rotate(c.rot, v3(q[0], q[1], q[2])));
            *out_surface = add(face, scale(*out_normal, c.radius));
            distance = -(e[axis] - absf(v[axis])) - c.radius;
        } else {
            const ages_vec3 closest = add(c.a, quat_rotate(c.rot, v3(q[0], q[1], q[2])));
            distance = from_axis_point(p, closest, c.radius, out_normal, out_surface);
        }
    } else {
        distance = from_axis_point(p, c.a, c.radius, out_normal, out_surface);
    }
    *out_velocity = add(c.linear_velocity, cross(c.angular_velocity, sub(*out_surface, pivot)));
    return distance;
}

} // namespace hair
} // namespace ages
