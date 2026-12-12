// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// sim_test_body.hpp - a rigid body and an analytic ground for the VehicleSim
// tests, in the sim frame (X forward, Y right, Z up, cm). Our own code: a
// semi-implicit Euler step with box inertia, gravity along -Z, and wheel
// traces against a ground plane at z = 0 plus an optional ramp plane.
#ifndef AGES_VEHICLE_SIM_TEST_BODY_HPP
#define AGES_VEHICLE_SIM_TEST_BODY_HPP

#include <cstdint>

#include "ages/core/dmath.hpp"
#include "src/vehicle_sim.hpp"

namespace sim_test {

using ages::vehicle::SimBody;
using ages::vehicle::SimForces;
using ages::vehicle::SimHit;
using ages::vehicle::SimQuery;
using ages::vehicle::SimVec3;
using ages::vehicle::SimQuat;
namespace dm = ages::dmath;

constexpr float kGravity = 980.0f; // cm/s^2

// ---- ground ----------------------------------------------------------------

struct Plane {
    SimVec3 point;
    SimVec3 normal; // unit
};

struct World {
    Plane ground = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    bool has_ramp = false;
    Plane ramp = {};
    float friction = 0.7f;
    bool airborne = false; // every trace misses

    // A ramp rising toward +X from x = start, `degrees` above the ground.
    void add_ramp(float start, float degrees)
    {
        float s, c;
        dm::sincos(degrees * dm::kPi / 180.0f, &s, &c);
        ramp = {{start, 0.0f, 0.0f}, {-s, 0.0f, c}};
        has_ramp = true;
    }

    // First hit of a ray (radius 0) or sphere sweep with one plane, from above.
    static bool hit_plane(const Plane& plane, const SimQuery& q, SimHit& best)
    {
        const float height = dm::dot(dm::sub(q.origin, plane.point), plane.normal) - q.radius;
        const float closing = -dm::dot(q.direction, plane.normal);
        if (height < 0.0f || closing <= 1e-6f) return false;
        const float t = height / closing;
        if (t > q.distance || (best.flags != 0 && t >= best.distance)) return false;
        const SimVec3 centre = dm::add(q.origin, dm::scale(q.direction, t));
        best.position = dm::sub(centre, dm::scale(plane.normal, q.radius));
        best.distance = t;
        best.normal = plane.normal;
        best.flags = AGES_VEHICLE_HIT;
        return true;
    }

    SimHit trace(const SimQuery& q) const
    {
        SimHit hit = {};
        hit.friction = friction;
        if (airborne || q.distance <= 0.0f) return hit;
        hit_plane(ground, q, hit);
        if (has_ramp) hit_plane(ramp, q, hit);
        return hit;
    }
};

// ---- rigid body --------------------------------------------------------------

struct Body {
    SimVec3 pos = {0.0f, 0.0f, 0.0f};     // vehicle frame origin
    SimQuat rot = {0.0f, 0.0f, 0.0f, 1.0f};
    SimVec3 velocity = {0.0f, 0.0f, 0.0f}; // of the centre of mass
    SimVec3 omega = {0.0f, 0.0f, 0.0f};
    SimVec3 com_local = {0.0f, 0.0f, 0.0f};
    float mass = 1500.0f;
    SimVec3 half_extents = {230.0f, 95.0f, 60.0f};
    bool sleeping = false;

    SimVec3 world_com() const { return dm::add(pos, dm::quat_rotate(rot, com_local)); }
    float forward_speed() const
    {
        return dm::dot(velocity, dm::quat_rotate(rot, dm::v3(1.0f, 0.0f, 0.0f)));
    }
    float speed() const { return dm::length(velocity); }

    SimBody sim_body() const
    {
        SimBody b = {};
        b.pose.rot = rot;
        b.pose.pos = pos;
        b.linear_velocity = velocity;
        b.angular_velocity = omega;
        b.center_of_mass = world_com();
        b.mass = mass;
        b.flags = sleeping ? AGES_VEHICLE_BODY_SLEEPING : 0u;
        return b;
    }

    void integrate(const SimForces& f, float dt)
    {
        // The host's part of the contract: sleep when asked, wake when told.
        if (f.flags & AGES_VEHICLE_FORCE_ASLEEP)
        {
            sleeping = true;
            velocity = omega = dm::v3(0.0f, 0.0f, 0.0f);
            return;
        }
        sleeping = false;

        const SimVec3 half_sq = dm::mul(half_extents, half_extents);
        const SimVec3 inertia = {mass / 3.0f * (half_sq.y + half_sq.z), mass / 3.0f * (half_sq.x + half_sq.z),
                                 mass / 3.0f * (half_sq.x + half_sq.y)};
        SimVec3 tl = dm::quat_rotate(dm::quat_conjugate(rot), f.torque);
        tl = {tl.x / inertia.x, tl.y / inertia.y, tl.z / inertia.z};
        const SimVec3 alpha = dm::add(dm::quat_rotate(rot, tl), f.angular_acceleration);

        SimVec3 accel = dm::scale(f.force, 1.0f / mass);
        accel.z -= kGravity;
        velocity = dm::add(velocity, dm::scale(accel, dt));
        omega = dm::add(omega, dm::scale(alpha, dt));

        const SimVec3 com = dm::add(world_com(), dm::scale(velocity, dt));
        const SimQuat spin = {omega.x * 0.5f * dt, omega.y * 0.5f * dt, omega.z * 0.5f * dt, 0.0f};
        const SimQuat dq = dm::quat_mul(spin, rot);
        rot = dm::quat_normalize({rot.x + dq.x, rot.y + dq.y, rot.z + dq.z, rot.w + dq.w});
        pos = dm::sub(com, dm::quat_rotate(rot, com_local));
    }
};

} // namespace sim_test

#endif // AGES_VEHICLE_SIM_TEST_BODY_HPP
