// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// frame.hpp - host space <-> sim frame (docs/systems/vehicle/DESIGN.md section 8).
// The sim frame is X forward, Y right, Z up, left-handed, centimetres, and for a
// step it is centred on the chassis position `o`. Only frame.cpp reads the
// host's axes and units; the rest of the library converts through these calls.
#ifndef AGES_VEHICLE_FRAME_HPP
#define AGES_VEHICLE_FRAME_HPP

#include <stdint.h>

#include "ages/ages_vehicle.h"
#include "vehicle_sim.hpp"

namespace ages {
namespace vehicle {

struct Frame {
    ages_vec3 f, r, u; // host unit axes: forward, right, up
    float k;           // centimetres per host unit
    float h;           // +1 for a left-handed host like the sim, else -1
    ages_space source; // the validated host description, for the state blob

    // Polar vectors and lengths.
    ages_vec3 basis_in(ages_vec3 v) const;                  // components on (f, r, u)
    ages_vec3 basis_out(ages_vec3 s) const;                 // back to host axes
    ages_vec3 pos_in(ages_vec3 p, ages_vec3 o) const;       // k * basis_in(p - o)
    ages_vec3 pos_out(ages_vec3 s, ages_vec3 o) const;      // o + basis_out(s) / k
    ages_vec3 vec_in(ages_vec3 v) const;                    // velocity, force, offset: scaled
    ages_vec3 vec_out(ages_vec3 s) const;
    float length_in(float x) const { return x * k; }
    float length_out(float x) const { return x / k; }
    // Axial vectors, torques and rotations flip sense in a mirrored basis.
    ages_vec3 axial_in(ages_vec3 w) const;                  // rad/s, rad/s^2
    ages_vec3 axial_out(ages_vec3 s) const;
    ages_vec3 torque_in(ages_vec3 t) const;                 // kg * unit^2 / s^2
    ages_vec3 torque_out(ages_vec3 s) const;
    ages_quat quat_in(ages_quat q) const;
    ages_quat quat_out(ages_quat q) const;
};

// Validates the host's space (unit orthogonal axes, handedness agreeing with
// right = +/- cross(up, forward), meters_per_unit > 0) and fills *out.
bool frame_from_space(const ages_space& s, Frame* out);

// A copy of `in` with the geometric fields (positions, offsets, axes, radius,
// width, travels) in the vehicle sim frame and centimetres, ready for
// VehicleSim::configure. The arrays must hold AGES_VEHICLE_MAX_* elements and
// stay alive as long as *out is used. Every other field is unchanged.
void frame_desc_to_sim(const Frame& frame, const ages_vehicle_desc& in, ages_vehicle_desc* out,
                       ages_vehicle_wheel_desc* wheels, ages_vehicle_aerofoil_desc* aerofoils,
                       ages_vehicle_thruster_desc* thrusters);

// Per step. `o` is the chassis position (host units) the step is centred on.
SimBody frame_body_to_sim(const Frame& frame, const ages_vehicle_body& body);
SimVec3 frame_gravity_to_sim(const Frame& frame, ages_vec3 gravity);
ages_vehicle_wheel_query frame_query_to_host(const Frame& frame, ages_vec3 o, const SimQuery& q);
// Non-finite hit data counts as a miss.
SimHit frame_hit_to_sim(const Frame& frame, ages_vec3 o, const ages_vehicle_wheel_hit& hit);
ages_vehicle_body_force frame_forces_to_host(const Frame& frame, const SimForces& forces);
ages_vehicle_wheel_state frame_wheel_to_host(const Frame& frame, ages_vec3 o, const SimWheelOut& wheel);
// Fills everything but size, version, wheel_count and user.
void frame_telemetry_to_host(const Frame& frame, const SimTelemetry& in, ages_vehicle_telemetry* out);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_FRAME_HPP
