// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The substep loop of one guide (docs/systems/hair/DESIGN.md section 4). The
// constraint maths is the ported kernels; their order is ours.
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

using namespace ages::dmath;

float curve_sample(const float* samples, float u)
{
    const float x = (u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u)) * (float)(AGES_HAIR_CURVE_SAMPLES - 1u);
    uint32_t i = (uint32_t)x;
    if (i >= AGES_HAIR_CURVE_SAMPLES - 1u) return samples[AGES_HAIR_CURVE_SAMPLES - 1u];
    const float t = x - (float)i;
    return samples[i] + (samples[i + 1u] - samples[i]) * t;
}

namespace {

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

ages_quat nlerp(ages_quat a, ages_quat b, float t)
{
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -1.0f : 1.0f;
    return quat_normalize(ages_quat{a.x + (s * b.x - a.x) * t, a.y + (s * b.y - a.y) * t,
                                    a.z + (s * b.z - a.z) * t, a.w + (s * b.w - a.w) * t});
}

// Frame of a unique triangle (formula in ages_hair_asset.h).
void triangle_frame(ages_vec3 v0, ages_vec3 v1, ages_vec3 v2, float b1, float b2, ages_vec3* origin,
                    ages_quat* rot)
{
    *origin = add(add(scale(v0, 1.0f - b1 - b2), scale(v1, b1)), scale(v2, b2));
    const ages_vec3 x = normalize(sub(v1, v0));
    const ages_vec3 z = normalize(cross(sub(v1, v0), sub(v2, v0)));
    if (length_sq(x) < 0.5f || length_sq(z) < 0.5f) {
        *rot = quat_identity();
        return;
    }
    // Rotation taking the x axis to x, then the rotated z axis to z.
    const ages_quat first = quat_between(v3(1.0f, 0.0f, 0.0f), x);
    const ages_vec3 z0 = quat_rotate(first, v3(0.0f, 0.0f, 1.0f));
    const float angle = atan2(dot(cross(z0, z), x), dot(z0, z));
    *rot = quat_normalize(quat_mul(quat_axis_angle(x, angle), first));
}

// Rigid motion of the guide's root from groom space (cm) to its skinned place.
RootDelta root_delta(const FrameEntry& e, const Asset* binding, uint32_t guide)
{
    RootDelta d = {quat_identity(), v3(0.0f, 0.0f, 0.0f)};
    if (!binding) return d;
    const hair_binding_view& b = binding->binding;
    const ages_hair_root& root = b.guide_roots[guide];
    const ages_hair_triangle& tri = b.triangles[root.triangle];
    const uint32_t ids[3] = {tri.v0, tri.v1, tri.v2};
    ages_vec3 rest[3], now[3];
    const uint8_t* data = static_cast<const uint8_t*>(e.input.skinned_vertices.data);
    for (int k = 0; k < 3; ++k) {
        rest[k] = scale(b.rest_vertices[ids[k]], e.unit_to_cm);
        ages_vec3 p;
        memcpy(&p, data + (uint64_t)ids[k] * e.input.skinned_vertices.stride, sizeof(p));
        now[k] = finite3(p) ? scale(p, e.unit_to_cm) : rest[k];
    }
    ages_vec3 rest_origin, now_origin;
    ages_quat rest_rot, now_rot;
    triangle_frame(rest[0], rest[1], rest[2], root.b1, root.b2, &rest_origin, &rest_rot);
    triangle_frame(now[0], now[1], now[2], root.b1, root.b2, &now_origin, &now_rot);
    d.rot = quat_normalize(quat_mul(now_rot, quat_conjugate(rest_rot)));
    d.pos = sub(now_origin, quat_rotate(d.rot, rest_origin));
    return d;
}

void collide(const ages_hair_epic_guide& g, const FrameEntry& e, const LocalCollider* colliders,
             const float* radius_cm, bool projection, uint32_t* contacts)
{
    const ages_hair_params& p = e.instance->params;
    for (uint32_t i = 2u; i < g.count; ++i) {
        for (uint32_t c = 0u; c < e.collider_count; ++c) {
            ages_vec3 normal, surface, surface_velocity;
            const float d = collider_distance(colliders[e.first_collider + c], g.position[i], &normal, &surface,
                                              &surface_velocity);
            if (!(d < radius_cm[i])) continue;
            const ages_vec3 velocity = scale(sub(g.position[i], g.previous[i]), 1.0f / e.h);
            const ages_vec3 delta_velocity = scale(sub(velocity, surface_velocity), e.h);
            *contacts += (uint32_t)ages_hair_epic_contact_response(
                sub(g.position[i], surface), delta_velocity, normal, radius_cm[i], p.static_friction,
                p.kinetic_friction, projection ? 1 : 0, &g.position[i]);
        }
    }
}

} // namespace

void simulate_guide(const FrameEntry& e, const Asset* binding, const LocalCollider* colliders, uint32_t guide)
{
    Instance& in = *e.instance;
    const ages_hair_params& p = in.params;
    const uint32_t n = in.nodes;
    const uint32_t base = guide * n;

    ages_vec3* position = in.position.data() + base;
    ages_vec3* previous = in.previous.data() + base;
    ages_vec3* velocity = in.velocity.data() + base;
    ages_vec3* offset_prev = in.offset_prev.data() + base;
    ages_vec3* offset_cur = in.offset_cur.data() + base;
    const ages_vec3* rest = in.rest.data() + base;

    const RootDelta now = root_delta(e, binding, guide);
    ages_vec3 skinned_now[kMaxNodes];
    for (uint32_t i = 0u; i < n; ++i) {
        skinned_now[i] = add(quat_rotate(now.rot, scale(rest[i], e.unit_to_cm)), now.pos);
    }

    uint32_t contacts = 0u;
    if (e.reset || !e.simulate || !in.initialised) {
        for (uint32_t i = 0u; i < n; ++i) {
            position[i] = previous[i] = skinned_now[i];
            velocity[i] = offset_prev[i] = offset_cur[i] = v3(0.0f, 0.0f, 0.0f);
        }
        in.root_prev[guide] = now;
        in.contacts[guide] = 0u;
    } else if (e.steps > 0u) {
        const RootDelta before = in.root_prev[guide];
        const float h = e.h;

        // Per-node constants of this frame.
        float rest1[kMaxNodes], thickness[kMaxNodes], radius[kMaxNodes];
        float stretch_c[kMaxNodes], stretch_w[kMaxNodes], bend_c[kMaxNodes], bend_w[kMaxNodes];
        ages_vec3 rest_dir[kMaxNodes];
        const float stretch_young = p.stretch_stiffness_gpa * AGES_HAIR_EPIC_GPA_TO_CGS;
        const float bend_young = p.bend_stiffness_gpa * AGES_HAIR_EPIC_GPA_TO_CGS;
        const float thickness_cm = p.thickness_mm * 0.1f;
        for (uint32_t i = 0u; i < n; ++i) {
            const float u = i > 0u ? (float)(i - 1u) / (float)(n - 2u) : 0.0f;
            rest1[i] = in.rest_length1[base + i] * e.unit_to_cm;
            rest_dir[i] = scale(in.rest_direction[base + i], e.unit_to_cm);
            thickness[i] = thickness_cm * curve_sample(p.thickness_scale, u);
            radius[i] = p.collision_radius_mm * 0.1f * curve_sample(p.radius_scale, u);
            const float pair = i > 0u ? in.inv_mass[base + i] + in.inv_mass[base + i - 1u] : 0.0f;
            ages_hair_epic_spring_setup(stretch_young * curve_sample(p.stretch_scale, u), thickness[i], rest1[i], h,
                                        p.stretch_damping, pair, &stretch_c[i], &stretch_w[i]);
            ages_hair_epic_spring_setup(bend_young * curve_sample(p.bend_scale, u), thickness[i], rest1[i], h,
                                        p.bend_damping, pair, &bend_c[i], &bend_w[i]);
        }
        ages_quat orientation[kMaxNodes];
        ages_hair_epic_guide g = {position, previous, orientation, in.inv_mass.data() + base, n, 0u};

        for (uint32_t step = 0u; step < e.steps; ++step) {
            const float t = (float)(step + 1u) / (float)e.steps;
            const ages_quat root_rot = nlerp(before.rot, now.rot, t);

            // Skinned rest of this substep; nodes 0 and 1 follow it.
            ages_vec3 target[kMaxNodes];
            for (uint32_t i = 0u; i < n; ++i) {
                const ages_vec3 r = scale(rest[i], e.unit_to_cm);
                const ages_vec3 a = add(quat_rotate(before.rot, r), before.pos);
                const ages_vec3 b = add(quat_rotate(now.rot, r), now.pos);
                target[i] = lerp(a, b, t);
                previous[i] = position[i];
            }
            position[0] = target[0];
            position[1] = target[1];

            // Node i is not advected yet and previous[i - 1] is node i - 1 before this
            // step, so the drag tangent is the pre-step edge, as in the parallel original.
            for (uint32_t i = 2u; i < n; ++i) {
                const float mass = in.inv_mass[base + i] > 0.0f ? in.mass[base + i] : 0.0f;
                const ages_vec3 edge = sub(position[i], previous[i - 1u]);
                ages_vec3 force, gradient;
                ages_hair_epic_air_drag(p.air_drag, e.air_velocity, thickness[i], edge, velocity[i], &force, &gradient);
                force = add(force, scale(e.gravity, mass));
                ages_hair_epic_advect(mass, force, gradient, h, &e.motion, &velocity[i], &position[i]);
            }

            // Material frames: transported from the root frame along the current guide.
            orientation[0] = quat_normalize(quat_mul(root_rot, in.root_frame[guide]));
            for (uint32_t i = 1u; i < n; ++i) orientation[i] = orientation[0];
            ages_hair_epic_material_frames_compute(&g);

            float stretch_l[kMaxNodes];
            ages_vec3 bend_l[kMaxNodes];
            for (uint32_t i = 0u; i < n; ++i) {
                stretch_l[i] = 0.0f;
                bend_l[i] = v3(0.0f, 0.0f, 0.0f);
            }
            for (uint32_t it = 0u; it < p.iterations; ++it) {
                if (p.flags & AGES_HAIR_PARAM_SOLVE_STRETCH) {
                    ages_hair_epic_spring_solve(&g, 1u, rest1, h, p.stretch_damping, stretch_c, stretch_w, stretch_l);
                }
                if (p.flags & AGES_HAIR_PARAM_SOLVE_BEND) {
                    ages_hair_epic_angular_solve(&g, rest_dir, rest1, h, p.bend_damping, bend_c, bend_w, bend_l);
                }
                if (p.flags & AGES_HAIR_PARAM_SOLVE_COLLISION) {
                    collide(g, e, colliders, radius, false, &contacts);
                }
            }
            if (p.flags & AGES_HAIR_PARAM_PROJECT_STRETCH) {
                ages_hair_epic_spring_project(&g, 1u, rest1, stretch_young, thickness_cm, h);
            }
            if (p.flags & AGES_HAIR_PARAM_PROJECT_BEND) {
                ages_hair_epic_angular_project(&g, rest_dir, rest1, bend_young, thickness_cm, h);
            }
            if (p.flags & AGES_HAIR_PARAM_PROJECT_COLLISION) {
                collide(g, e, colliders, radius, true, &contacts);
            }

            bool ok = true;
            for (uint32_t i = 2u; i < n; ++i) ok = ok && finite3(position[i]);
            for (uint32_t i = 0u; i < n; ++i) {
                if (!ok) {
                    position[i] = previous[i] = target[i];
                }
                velocity[i] = scale(sub(position[i], previous[i]), 1.0f / h);
                offset_prev[i] = offset_cur[i];
                offset_cur[i] = sub(position[i], target[i]);
            }
        }
        in.root_prev[guide] = now;
        in.contacts[guide] = contacts;
    }

    // Output: offset from the skinned rest, between the last two steps, in instance units.
    ages_hair_gpu_guide_delta* out = static_cast<ages_hair_gpu_guide_delta*>(e.input.out_deltas.data);
    const float cm_to_unit = 1.0f / e.unit_to_cm;
    for (uint32_t k = 0u; k < in.points; ++k) {
        const ages_vec3 d = scale(lerp(offset_prev[k + 1u], offset_cur[k + 1u], e.alpha), cm_to_unit);
        ages_hair_gpu_guide_delta& o = out[guide * in.points + k];
        o.delta[0] = d.x;
        o.delta[1] = d.y;
        o.delta[2] = d.z;
        o._pad0 = 0u;
    }
}

} // namespace hair
} // namespace ages
