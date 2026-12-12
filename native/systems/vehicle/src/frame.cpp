// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// frame.cpp - the one place that knows the host's axes and units (DESIGN 8.1).

#include "frame.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace vehicle {

namespace dm = ages::dmath;

namespace {

constexpr float kCmPerMetre = 100.0f;

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool unit(ages_vec3 v)
{
    return finite3(v) && __builtin_fabsf(dm::length_sq(v) - 1.0f) <= 2e-3f;
}

bool orthogonal(ages_vec3 a, ages_vec3 b) { return __builtin_fabsf(dm::dot(a, b)) <= 1e-3f; }

} // namespace

bool frame_from_space(const ages_space& s, Frame* out)
{
    if (s.size < sizeof(ages_space) || s.version != AGES_SPACE_VERSION) return false;
    if (!unit(s.up) || !unit(s.forward) || !unit(s.right)) return false;
    if (!orthogonal(s.up, s.forward) || !orthogonal(s.up, s.right) || !orthogonal(s.forward, s.right)) return false;
    if (!(s.meters_per_unit > 1e-6f) || !(s.meters_per_unit < 1e6f)) return false;
    // cross(up, forward) is "right" in the sim's left-handed convention.
    const float side = dm::dot(dm::cross(s.up, s.forward), s.right);
    const float h = side > 0.0f ? 1.0f : -1.0f;
    if (s.handedness != (h > 0.0f ? AGES_HANDED_LEFT : AGES_HANDED_RIGHT)) return false;
    out->f = s.forward;
    out->r = s.right;
    out->u = s.up;
    out->k = kCmPerMetre * s.meters_per_unit;
    out->h = h;
    out->source = s;
    out->source.size = sizeof(ages_space);
    out->source._pad0 = 0;
    return true;
}

ages_vec3 Frame::basis_in(ages_vec3 v) const { return dm::v3(dm::dot(v, f), dm::dot(v, r), dm::dot(v, u)); }

ages_vec3 Frame::basis_out(ages_vec3 s) const
{
    return dm::add(dm::add(dm::scale(f, s.x), dm::scale(r, s.y)), dm::scale(u, s.z));
}

ages_vec3 Frame::vec_in(ages_vec3 v) const { return dm::scale(basis_in(v), k); }
ages_vec3 Frame::vec_out(ages_vec3 s) const { return dm::scale(basis_out(s), 1.0f / k); }
ages_vec3 Frame::pos_in(ages_vec3 p, ages_vec3 o) const { return vec_in(dm::sub(p, o)); }
ages_vec3 Frame::pos_out(ages_vec3 s, ages_vec3 o) const { return dm::add(o, vec_out(s)); }
ages_vec3 Frame::axial_in(ages_vec3 w) const { return dm::scale(basis_in(w), h); }
ages_vec3 Frame::axial_out(ages_vec3 s) const { return dm::scale(basis_out(s), h); }
ages_vec3 Frame::torque_in(ages_vec3 t) const { return dm::scale(basis_in(t), h * k * k); }
ages_vec3 Frame::torque_out(ages_vec3 s) const { return dm::scale(basis_out(s), h / (k * k)); }

ages_quat Frame::quat_in(ages_quat q) const
{
    const ages_vec3 v = axial_in(dm::v3(q.x, q.y, q.z));
    return ages_quat{ v.x, v.y, v.z, q.w };
}

ages_quat Frame::quat_out(ages_quat q) const
{
    const ages_vec3 v = axial_out(dm::v3(q.x, q.y, q.z));
    return ages_quat{ v.x, v.y, v.z, q.w };
}

void frame_desc_to_sim(const Frame& frame, const ages_vehicle_desc& in, ages_vehicle_desc* out,
                       ages_vehicle_wheel_desc* wheels, ages_vehicle_aerofoil_desc* aerofoils,
                       ages_vehicle_thruster_desc* thrusters)
{
    *out = in;
    for (uint32_t i = 0; i < in.wheel_count; ++i) {
        ages_vehicle_wheel_desc w = in.wheels[i];
        w.position = frame.vec_in(w.position);
        w.radius = frame.length_in(w.radius);
        w.width = frame.length_in(w.width);
        w.suspension_force_offset = frame.vec_in(w.suspension_force_offset);
        w.suspension_max_raise = frame.length_in(w.suspension_max_raise);
        w.suspension_max_drop = frame.length_in(w.suspension_max_drop);
        const ages_vec3 a = w.suspension_axis;
        w.suspension_axis = (a.x == 0.0f && a.y == 0.0f && a.z == 0.0f)
                                ? dm::v3(0.0f, 0.0f, -1.0f)
                                : dm::normalize(frame.basis_in(a), dm::v3(0.0f, 0.0f, -1.0f));
        wheels[i] = w;
    }
    for (uint32_t i = 0; i < in.aerofoil_count; ++i) {
        ages_vehicle_aerofoil_desc a = in.aerofoils[i];
        a.offset = frame.vec_in(a.offset);
        a.up_axis = dm::normalize(frame.basis_in(a.up_axis), dm::v3(0.0f, 0.0f, 1.0f));
        aerofoils[i] = a;
    }
    for (uint32_t i = 0; i < in.thruster_count; ++i) {
        ages_vehicle_thruster_desc t = in.thrusters[i];
        t.offset = frame.vec_in(t.offset);
        t.axis = dm::normalize(frame.basis_in(t.axis), dm::v3(1.0f, 0.0f, 0.0f));
        thrusters[i] = t;
    }
    out->wheels = in.wheel_count ? wheels : nullptr;
    out->aerofoils = in.aerofoil_count ? aerofoils : nullptr;
    out->thrusters = in.thruster_count ? thrusters : nullptr;
}

SimBody frame_body_to_sim(const Frame& frame, const ages_vehicle_body& body)
{
    const ages_vec3 o = body.transform.pos;
    SimBody s;
    s.pose.rot = dm::quat_normalize(frame.quat_in(body.transform.rot));
    s.pose.pos = dm::v3(0.0f, 0.0f, 0.0f);
    s.linear_velocity = frame.vec_in(body.linear_velocity);
    s.angular_velocity = frame.axial_in(body.angular_velocity);
    s.center_of_mass = frame.pos_in(body.center_of_mass, o);
    s.mass = body.mass;
    s.flags = body.flags;
    return s;
}

SimVec3 frame_gravity_to_sim(const Frame& frame, ages_vec3 gravity) { return frame.vec_in(gravity); }

ages_vehicle_wheel_query frame_query_to_host(const Frame& frame, ages_vec3 o, const SimQuery& q)
{
    ages_vehicle_wheel_query out;
    out.origin = frame.pos_out(q.origin, o);
    out.radius = frame.length_out(q.radius);
    out.direction = frame.basis_out(q.direction);
    out.distance = frame.length_out(q.distance);
    return out;
}

SimHit frame_hit_to_sim(const Frame& frame, ages_vec3 o, const ages_vehicle_wheel_hit& hit)
{
    SimHit s = {};
    if (!(hit.flags & AGES_VEHICLE_HIT)) return s;
    if (!finite3(hit.position) || !finite3(hit.normal) || !__builtin_isfinite(hit.distance)
        || !__builtin_isfinite(hit.friction))
        return s;
    s.position = frame.pos_in(hit.position, o);
    s.distance = frame.length_in(hit.distance);
    s.normal = frame.basis_in(hit.normal);
    s.friction = hit.friction;
    s.flags = hit.flags;
    s.surface = hit.surface;
    return s;
}

ages_vehicle_body_force frame_forces_to_host(const Frame& frame, const SimForces& forces)
{
    ages_vehicle_body_force out = {};
    out.force = frame.vec_out(forces.force);
    out.torque = frame.torque_out(forces.torque);
    out.angular_acceleration = frame.axial_out(forces.angular_acceleration);
    out.flags = forces.flags;
    return out;
}

ages_vehicle_wheel_state frame_wheel_to_host(const Frame& frame, ages_vec3 o, const SimWheelOut& wheel)
{
    ages_vehicle_wheel_state s = {};
    s.local.rot = frame.quat_out(wheel.local.rot);
    s.local.pos = frame.vec_out(wheel.local.pos);
    s.local.scale = dm::v3(1.0f, 1.0f, 1.0f);
    s.contact_point = frame.pos_out(wheel.contact_point, o);
    s.steering_angle = wheel.steering_angle;
    s.contact_force = frame.vec_out(wheel.contact_force);
    // The sim keeps it in (-2pi, 2pi); the ABI promises [0, 2pi).
    float angle = wheel.angular_position;
    if (angle < 0.0f) angle += dm::kTwoPi;
    s.angular_position = angle < dm::kTwoPi ? angle : 0.0f;
    s.skid_normal = frame.basis_out(wheel.skid_normal);
    s.angular_velocity = wheel.angular_velocity;
    s.suspension_offset = frame.length_out(wheel.suspension_offset);
    s.spring_force = wheel.spring_force / frame.k;
    s.normalized_suspension_length = wheel.normalized_suspension_length;
    s.slip_angle = wheel.slip_angle;
    s.slip_magnitude = frame.length_out(wheel.slip_magnitude);
    s.skid_magnitude = frame.length_out(wheel.skid_magnitude);
    s.drive_torque = wheel.drive_torque;
    s.brake_torque = wheel.brake_torque;
    s.load = wheel.load / frame.k;
    s.flags = wheel.flags;
    s.surface = wheel.surface;
    return s;
}

void frame_telemetry_to_host(const Frame& frame, const SimTelemetry& in, ages_vehicle_telemetry* out)
{
    out->gear = in.gear;
    out->target_gear = in.target_gear;
    out->engine_rpm = in.engine_rpm;
    out->engine_torque = in.engine_torque;
    out->transmission_torque = in.transmission_torque;
    out->forward_speed = frame.length_out(in.forward_speed);
    out->forward_acceleration = frame.length_out(in.forward_acceleration);
    out->flags = in.flags;
    // Already (forward, right, up) components; only the length unit changes.
    out->local_velocity = dm::scale(in.local_velocity, 1.0f / frame.k);
    out->local_g_force = in.local_g_force;
    out->steering = in.steering;
    out->throttle = in.throttle;
    out->brake = in.brake;
    out->handbrake = in.handbrake;
    out->pitch = in.pitch;
    out->roll = in.roll;
    out->yaw = in.yaw;
}

} // namespace vehicle
} // namespace ages
