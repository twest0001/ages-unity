// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Water/Source/Runtime/Private/BuoyancyComponent.cpp, Engine/Plugins/Experimental/Water/Source/Runtime/Public/BuoyancyComponentSimulation.h, Engine/Plugins/Experimental/Water/Source/Runtime/Public/BuoyancyTypes.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "src/water_core.h"

#include "ages/core/dmath.hpp"

// Upstream has two copies of the river forces. This ports the one in
// BuoyancyComponentSimulation.h, which has the path width, the negative shore
// push and the lateral-push and upstream flags of ages_water_buoyancy.
//
// Units: upstream works in cm and cm/s^2. Accelerations it produces are turned
// into host units with "cm", and speeds are turned into km/h before its
// coefficients, so the default numbers keep their meaning.

namespace ages {
namespace water {

namespace {

float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// FVector::GetSafeNormal2D and a zeroed vertical component.
ages_vec3 horizontal(const ages_vec3& up, const ages_vec3& v)
{
    return dmath::sub(v, dmath::scale(up, dmath::dot(v, up)));
}

ages_vec3 clamped_size(const ages_vec3& v, float max)
{
    const float length = dmath::length(v);
    return length > max && length > 0.0f ? dmath::scale(v, max / length) : v;
}

struct RiverPontoon {
    bool found;
    ages_vec3 center;
    ages_vec3 water_velocity; // flow at the pontoon
    RiverInfo info;
};

// FBuoyancyComponentSim::ApplyTorqueForDownstreamAngularRotation; the result is
// an angular acceleration. Upstream passes an unnormalised flow velocity to
// FindBetweenNormals, which for a real flow gives about twice the angle and a
// half turn past 90 degrees; the true angle is used here.
ages_vec3 downstream_turn(const Frame& frame, const ages_water_buoyancy& p, const ages_quat& rotation,
                          const ages_water_floater_state& state, const ages_vec3& water_velocity)
{
    const ages_vec3 none = dmath::v3(0.0f, 0.0f, 0.0f);
    const ages_vec3 from = dmath::normalize(dmath::quat_rotate(rotation, p.downstream_axis), none);
    const ages_vec3 to = dmath::normalize(water_velocity, none);
    if (dmath::length_sq(from) == 0.0f || dmath::length_sq(to) == 0.0f) return none;
    const ages_vec3 cross = dmath::cross(from, to);
    const float sine = dmath::length(cross), cosine = dmath::dot(from, to);
    const ages_vec3 axis =
        sine > 1e-6f ? dmath::scale(cross, 1.0f / sine) : (cosine < 0.0f ? frame.up : none);
    const float degrees = dmath::atan2(sine, cosine) * (180.0f / dmath::kPi);
    float strength =
        degrees * p.downstream_stiffness - dmath::dot(state.angular_velocity, axis) * p.downstream_damping;
    strength = clamp(strength * p.downstream_strength, -p.downstream_max_accel, p.downstream_max_accel);
    return dmath::scale(axis, strength);
}

// FBuoyancyComponentSim::ComputeWaterForce; the result is an acceleration.
ages_vec3 river_accel(const Frame& frame, const ages_water_buoyancy& p, const ages_vec3& body_velocity,
                      const RiverPontoon& river, float dt)
{
    const float u = frame.units_per_meter;
    const float cm = 0.01f * u;
    const ages_vec3 none = dmath::v3(0.0f, 0.0f, 0.0f);

    ages_vec3 push_direction;
    float push_scale = 1.0f;
    if (p.shore_push_factor >= 0.0f) {
        // Away from the spline.
        push_direction = dmath::normalize(horizontal(frame.up, dmath::sub(river.center, river.info.spline_point)), none);
    } else {
        const ages_vec3 to_center = horizontal(frame.up, dmath::sub(river.info.spline_point, river.center));
        const float distance = dmath::length(to_center);
        push_direction = dmath::normalize(to_center, none);
        const float path = p.river_path_width_m * u;
        if (distance - path > 0.0f) {
            push_scale = (distance - path) / path; // pull back towards the path
        } else {
            // Damp sideways motion inside the path.
            const float limit = p.max_water_accel_m_s2 * u;
            const float drag = limit > 0.0f ? -(dmath::dot(body_velocity, push_direction) / limit) : 0.0f;
            push_scale = drag * (2.0f * distance / path);
        }
    }

    const ages_vec3 flow = dmath::scale(river.info.spline_direction, river.info.speed);
    const ages_vec3 water_velocity = dmath::scale(flow, p.water_velocity_strength);
    float speed_in_water = dmath::dot(body_velocity, dmath::normalize(water_velocity, none));
    if (!(p.flags & AGES_WATER_FLOAT_CURRENT_UPSTREAM)) speed_in_water = __builtin_fabsf(speed_in_water);
    const bool apply = speed_in_water < river.info.speed;

    ages_vec3 accel = none;
    if (apply || (p.flags & AGES_WATER_FLOAT_ALWAYS_LATERAL_PUSH)) {
        const ages_vec3 lateral =
            dmath::scale(push_direction, push_scale * __builtin_fabsf(p.shore_push_factor) * cm / dt);
        accel = dmath::add(accel, clamped_size(lateral, p.max_shore_push_m_s2 * u));
    }
    if (apply)
        accel = dmath::add(accel, clamped_size(dmath::scale(water_velocity, 1.0f / dt), p.max_water_accel_m_s2 * u));
    return accel;
}

} // namespace

// UBuoyancyComponent::UpdatePontoons, ComputeBuoyancy and ApplyBuoyancy, then
// ComputeLinearDragForce, ComputeAngularDragTorque and the river forces.
void float_pontoons(const Frame& frame, const FloaterView& floater, const ages_water_floater_state& state,
                    double time, float dt, const Sampler& water, ages_water_floater_result& out,
                    ages_water_debug_pontoon* debug)
{
    const ages_water_buoyancy& p = *floater.params;
    const float u = frame.units_per_meter;
    const ages_vec3 up = frame.up;
    const ages_vec3 zero = dmath::v3(0.0f, 0.0f, 0.0f);
    const ages_quat rotation = dmath::quat_normalize(state.rotation);
    const ages_vec3 base = (p.flags & AGES_WATER_FLOAT_CENTER_ON_COM) ? state.center_of_mass : state.position;
    const ages_vec3 velocity = state.linear_velocity;

    // Vertical damping uses the body's velocity and only resists rising.
    const float rise = dmath::dot(velocity, up) / u; // m/s
    const float sign = rise > 0.0f ? 1.0f : (rise < 0.0f ? -1.0f : 0.0f);
    const float drag = p.damp_n_s_m * rise + sign * p.damp2_n_s2_m2 * rise * rise;
    const float damping = -(drag > 0.0f ? drag : 0.0f);

    // The coefficient ramps up with forward speed (planing).
    const float forward_kmh = dmath::dot(velocity, dmath::quat_rotate(rotation, frame.forward)) / u * 3.6f;
    const float ramp =
        clamp((forward_kmh - p.ramp_min_speed_kmh) / (p.ramp_max_speed_kmh - p.ramp_min_speed_kmh), 0.0f, 1.0f) *
        (p.ramp_max - 1.0f);
    const float coefficient = p.buoyancy_coefficient_n_m3 * (1.0f + ramp);

    uint32_t query = 0;
    if (p.flags & AGES_WATER_FLOAT_WAVES) query |= AGES_WATER_QUERY_WAVES;
    if (p.flags & AGES_WATER_FLOAT_SIMPLE_WAVES) query |= AGES_WATER_QUERY_SIMPLE_WAVES;
    const bool rivers = (p.flags & AGES_WATER_FLOAT_RIVER_FORCES) != 0;

    float submerged = 0.0f, total_volume = 0.0f, deepest = 0.0f;
    RiverPontoon river = {};
    for (uint32_t i = 0; i < floater.pontoon_count; ++i) {
        if (!(state.pontoon_mask & (1u << i))) continue;
        const ages_water_pontoon& pontoon = floater.pontoons[i];
        const float r = pontoon.radius;
        const ages_vec3 center = dmath::add(base, dmath::quat_rotate(rotation, pontoon.position));
        const float bottom = dmath::dot(center, up) - r;
        // The water is queried 100 cm below the pontoon's bottom.
        const ages_vec3 point = dmath::sub(center, dmath::scale(up, r + 1.0f * u));

        ages_water_sample sample;
        RiverInfo info = {};
        water.sample(water.self, point, time, query, sample, rivers ? &info : nullptr);
        const bool found = (sample.flags & AGES_WATER_SAMPLE_IN_WATER) != 0;
        const float level = found ? dmath::dot(point, up) + sample.immersion : bottom - 1.0f;
        const bool in_water = found && level - bottom >= 0.0f;
        const float immersion = in_water ? level - bottom : 0.0f;

        // Submerged volume of a sphere cut by a plane.
        const float h = clamp(level - bottom, 0.0f, 2.0f * r);
        const float volume = (dmath::kPi / 3.0f) * h * h * (3.0f * r - h);
        const float newtons = clamp(volume / (u * u * u) * coefficient + damping, 0.0f, p.max_force_n);
        const float lift = newtons * u * floater.pontoon_weights[i];

        const ages_vec3 force = dmath::scale(up, lift);
        out.force = dmath::add(out.force, force);
        out.torque = dmath::add(out.torque, dmath::cross(dmath::sub(center, state.center_of_mass), force));

        submerged += volume;
        total_volume += (4.0f * dmath::kPi / 3.0f) * r * r * r;
        if (in_water) {
            out.in_water_mask |= 1u << i;
            if (immersion > deepest || out.body.id == AGES_NULL_ID) {
                deepest = immersion;
                out.body = sample.body;
            }
        }
        // The configured river pontoon if it is in a river, else the first one.
        if (found && info.is_river && (!river.found || i == p.river_pontoon_index)) {
            river.found = true;
            river.center = center;
            river.water_velocity = sample.velocity;
            river.info = info;
        }
        if (debug) {
            debug[i].immersion = immersion;
            debug[i].position = center;
            debug[i].radius = r;
            debug[i].surface_position = found ? sample.surface_position : zero;
            debug[i].force_up = lift;
        }
    }

    out.immersion = deepest;
    out.submerged_fraction = total_volume > 0.0f ? clamp(submerged / total_volume, 0.0f, 1.0f) : 0.0f;
    if (out.in_water_mask) out.flags |= AGES_WATER_RESULT_IN_WATER;

    if (out.in_water_mask && (p.flags & AGES_WATER_FLOAT_DRAG)) {
        const ages_vec3 planar = horizontal(up, velocity);
        const float speed = dmath::length(planar);
        if (speed > 1e-6f) {
            const float kmh = speed / u * 3.6f;
            const float clamped = kmh < p.max_drag_speed_kmh ? kmh : p.max_drag_speed_kmh;
            const float resistance = clamped * p.drag_coefficient + clamped * clamped * p.drag_coefficient2; // cm/s^2
            out.accel = dmath::add(out.accel, dmath::scale(planar, -resistance * 0.01f * u / speed));
        }
        out.angular_accel =
            dmath::add(out.angular_accel, dmath::scale(state.angular_velocity, -p.angular_drag_coefficient));
    }

    if (rivers && river.found) {
        if (p.flags & AGES_WATER_FLOAT_DOWNSTREAM_TURN)
            out.angular_accel = dmath::add(out.angular_accel,
                                           downstream_turn(frame, p, rotation, state, river.water_velocity));
        out.accel = dmath::add(out.accel, river_accel(frame, p, velocity, river, dt));
    }
}

} // namespace water
} // namespace ages
