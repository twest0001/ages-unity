// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Shaders/DynamicWindEval.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Force volumes, transient events and push capsules acting on one bone.
#include "ages/epic/ages_wind_sim.hpp"

#include "../src/wind_math.hpp"

namespace ages {
namespace wind {
namespace sim {
namespace {

using namespace ages::dmath;

// Closest points of segments p1-q1 and p2-q2.
void closest_points(ages_vec3 p1, ages_vec3 q1, ages_vec3 p2, ages_vec3 q2, ages_vec3* c1, ages_vec3* c2)
{
    const ages_vec3 d1 = sub(q1, p1);
    const ages_vec3 d2 = sub(q2, p2);
    const ages_vec3 r = sub(p1, p2);
    const float a = dot(d1, d1);
    const float e = dot(d2, d2);
    const float f = dot(d2, r);
    float s = 0.0f;
    float t = 0.0f;
    if (a <= 1e-12f) {
        t = e > 1e-12f ? saturate(f / e) : 0.0f;
    } else {
        const float c = dot(d1, r);
        if (e <= 1e-12f) {
            s = saturate(-c / a);
        } else {
            const float b = dot(d1, d2);
            const float denom = a * e - b * b;
            s = denom > 1e-12f ? saturate((b * f - c * e) / denom) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = saturate(-c / a);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = saturate((b - c) / a);
            }
        }
    }
    *c1 = add(p1, scale(d1, s));
    *c2 = add(p2, scale(d2, t));
}

}  // namespace

ages_vec3 force_velocity(const LocalForce& force, ages_vec3 point)
{
    const ages_vec3 none = v3(0.0f, 0.0f, 0.0f);
    const bool directional = force.basis == AGES_WIND_FORCE_DIRECTIONAL;
    const ages_vec3 delta = sub(point, force.origin_m);
    // half_height turns the centre point into a segment along the axis.
    float axial = 0.0f;
    if (!directional && force.half_height_m > 0.0f) {
        axial = fclamp(dot(delta, force.axis), 0.0f, force.half_height_m);
    }
    const ages_vec3 from_segment = sub(delta, scale(force.axis, axial));

    const float lobe = saturate(force.lobe_amount);
    const float max_extent =
        force.radius_m * (force.basis == AGES_WIND_FORCE_RADIAL ? 1.0f + lobe : 1.0f);
    const float distance_sq_ = length_sq(from_segment);
    if (!directional && (distance_sq_ <= 1e-8f || distance_sq_ >= max_extent * max_extent)) return none;

    const float distance = directional ? 0.0f : sqrt(distance_sq_);
    const ages_vec3 radial = directional ? force.axis : scale(from_segment, 1.0f / distance);
    float extent = force.radius_m;
    float lobe_weight = 1.0f;
    float basis_weight = 1.0f;
    ages_vec3 push = radial;

    if (force.basis == AGES_WIND_FORCE_RADIAL && lobe > 0.0f) {
        const float cosine = dot(radial, force.axis);
        extent = force.radius_m * fmax2(1.0f + lobe * cosine, 1e-3f);
        lobe_weight = flerp(1.0f, saturate(0.5f + 0.5f * cosine), lobe);
        push = normalize(ages::dmath::lerp(radial, force.axis, lobe * 0.35f), radial);
    }
    if (directional) {
        push = force.axis;
    } else if (force.basis == AGES_WIND_FORCE_SWIRL) {
        const ages_vec3 across = sub(from_segment, scale(force.axis, dot(from_segment, force.axis)));
        const float across_sq = length_sq(across);
        if (across_sq <= 1e-6f) return none;
        const float radius = sqrt(across_sq);
        const float core = fmax2(force.swirl_core_radius_m, 0.01f);
        basis_weight = radius < core ? radius / core : core / radius;
        push = normalize(cross(force.axis, across));
    } else if (force.basis == AGES_WIND_FORCE_CONE) {
        const float cosine = dot(radial, force.axis);
        const float outer = ages::dmath::cos(force.cone_half_angle_rad);
        const float inner = ages::dmath::cos(force.cone_half_angle_rad * 0.75f);
        basis_weight = inner > outer ? smoothstep(outer, inner, cosine) : (cosine >= outer ? 1.0f : 0.0f);
        push = force.axis;
    }

    if ((!directional && distance >= extent) || !(basis_weight > 0.0f)) return none;

    const float falloff = (directional || force.falloff_power <= 0.0f)
                              ? 1.0f
                              : pow_(saturate(1.0f - distance / extent), force.falloff_power);
    // Falloff scales the pressure, not the speed, so it stays linear in force.
    const float pressure = force.pressure_pa * falloff * lobe_weight * basis_weight;
    const float speed = sqrt(2.0f * fabsf_(pressure) / kAirDensity) * (pressure < 0.0f ? -1.0f : 1.0f);
    return scale(push, speed);
}

void add_force_loads(const TrackEnv& env, const BoneProbe& probe, Load* load)
{
    if (env.force_count != 0u) {
        const ages_vec3 point = add(probe.position_m, quat_rotate(probe.global_rot, probe.bone->cop_offset_m));
        for (uint32_t i = 0; i < env.force_count; ++i) {
            const LocalForce& force = env.forces[i];
            add_wind_load(env, probe, force_velocity(force, point), force.turbulence_scale, force.turbulence_rate, load);
        }
    }
    // A capsule is a direct push: no turbulence, shedding or broadside area.
    for (uint32_t i = 0; i < env.capsule_count; ++i) {
        const LocalCapsule& capsule = env.capsules[i];
        if (!(capsule.radius_m > 0.0f)) continue;
        ages_vec3 on_branch, on_axis;
        closest_points(probe.parent_position_m, probe.position_m, capsule.a_m, capsule.b_m, &on_branch, &on_axis);
        const ages_vec3 apart = sub(on_branch, on_axis);
        const float distance = length(apart);
        if (distance >= capsule.radius_m) continue;
        const ages_vec3 push = distance > 1e-6f ? scale(apart, 1.0f / distance) : env.up;
        const float penetration = saturate((capsule.radius_m - distance) / capsule.radius_m);
        const float magnitude = capsule.strength * pow_(penetration, capsule.penetration_falloff);
        load->drag_torque =
            add(load->drag_torque, cross(sub(on_branch, probe.parent_position_m), scale(push, magnitude)));
    }
}

float event_pressure_pa(const ages_wind_event_desc& event, float age_s)
{
    if (!(age_s >= 0.0f)) return 0.0f;
    if (event.type == AGES_WIND_EVENT_FRIEDLANDER) {
        if (!(event.duration_s > 0.0f) || age_s > event.duration_s) return 0.0f;
        const float x = age_s / event.duration_s;
        const float rest = 1.0f - x;
        float wave = (1.0f - 4.0f * x) * rest * rest * rest;
        if (wave < 0.0f) wave *= fmax2(event.suction, 0.0f);
        return event.pressure_pa * wave;
    }
    if (event.type == AGES_WIND_EVENT_PULSE) {
        if (!(event.duration_s > 0.0f) || age_s > event.duration_s) return 0.0f;
        return event.pressure_pa * ages::dmath::sin(kPi * age_s / event.duration_s);
    }
    if (age_s < event.attack_s) return event.pressure_pa * (age_s / event.attack_s);
    if (age_s < event.attack_s + event.hold_s) return event.pressure_pa;
    const float into_decay = age_s - event.attack_s - event.hold_s;
    if (!(into_decay < event.decay_s)) return 0.0f;
    return event.pressure_pa * (1.0f - into_decay / event.decay_s);
}

}  // namespace sim
}  // namespace wind
}  // namespace ages
