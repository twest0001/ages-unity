// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// vehicle_sim.hpp - the internal contract between the vehicle tracks
// (docs/systems/vehicle/DESIGN.md section 4.5). Our own code.
//
//   Track A ports the sim maths into epic/core/ (configs and per-part sims).
//   Track B implements VehicleSim in epic/sim/ on top of Track A's code: the
//           per-step order of the source's wheeled simulation, setup
//           conversion, input smoothing and sleep.
//   Track C owns everything in src/ except this file's declarations: the
//           plugin, handles, the frame adapter (host space <-> sim frame), the
//           RANGE scheduling, the state blob and events. It calls only what is
//           declared here.
//
// The sim frame. Everything below is in the frame the ported code was written
// for, so it needs no axis edits: X forward, Y right, Z up (left-handed),
// centimetres, kilograms, seconds, radians. The world sim frame is the host
// world re-expressed on the ages_space basis (x = p.forward, y = p.right,
// z = p.up) and scaled by k = 100 * meters_per_unit; angular vectors also take
// the handedness sign h (DESIGN section 8). Track C does every conversion;
// nothing in epic/ reads ages_space.
//
// Changing this file changes the contract: the track that needs a change
// notes it in its track report, and the lead updates DESIGN 4.5.
#ifndef AGES_VEHICLE_SIM_HPP
#define AGES_VEHICLE_SIM_HPP

#include <cstdint>
#include "ages/ages_vehicle.h"

namespace ages {
namespace vehicle {

// The ABI's plain types, so ages::core helpers (core.hpp, dmath.hpp) apply.
using SimVec3 = ages_vec3;
using SimQuat = ages_quat;
struct SimPose { SimQuat rot; SimVec3 pos; };

// Chassis body state at the start of the step (world sim frame).
struct SimBody {
    SimPose pose;            // vehicle frame in the world
    SimVec3 linear_velocity; // cm/s, of the centre of mass
    SimVec3 angular_velocity;// rad/s
    SimVec3 center_of_mass;  // world, cm
    float mass;              // kg
    uint32_t flags;          // AGES_VEHICLE_BODY_*
};

// Raw inputs, as ages_vehicle_input (no unit change).
using SimInput = ages_vehicle_input;

// Wheel trace request and answer (world sim frame, cm). Same field meaning as
// ages_vehicle_wheel_query / ages_vehicle_wheel_hit.
struct SimQuery { SimVec3 origin; float radius; SimVec3 direction; float distance; };
struct SimHit {
    SimVec3 position; float distance;
    SimVec3 normal;   float friction;
    uint32_t flags;   uint32_t surface;
};

// Net result for the chassis (world sim frame). Force kg*cm/s^2 at the
// centre of mass, torque kg*cm^2/s^2, angular acceleration rad/s^2.
struct SimForces {
    SimVec3 force;
    SimVec3 torque;
    SimVec3 angular_acceleration;
    uint32_t flags;          // AGES_VEHICLE_FORCE_*
};

// Per-wheel output (sim frame, cm, N*m for torques). Same meaning as
// ages_vehicle_wheel_state; `local` is relative to the vehicle frame.
struct SimWheelOut {
    SimPose local;
    SimVec3 contact_point;   // world
    SimVec3 contact_force;   // world
    SimVec3 skid_normal;     // world
    float steering_angle;    // degrees
    float angular_position;  // rad
    float angular_velocity;  // rad/s
    float suspension_offset; // cm
    float spring_force;      // kg*cm/s^2
    float normalized_suspension_length;
    float slip_angle;        // rad
    float slip_magnitude;    // cm/s
    float skid_magnitude;    // cm/s
    float drive_torque;      // N*m
    float brake_torque;      // N*m
    float load;              // kg*cm/s^2
    uint32_t flags;          // AGES_VEHICLE_WHEEL_STATE_*
    uint32_t surface;
};

// Vehicle telemetry (sim frame). Speeds cm/s; local vectors in (X, Y, Z) =
// (forward, right, up), which is also the ABI's component order.
struct SimTelemetry {
    int32_t gear, target_gear;
    float engine_rpm, engine_torque, transmission_torque; // RPM, N*m, N*m
    float forward_speed, forward_acceleration;            // cm/s, cm/s^2
    SimVec3 local_velocity;                               // cm/s
    SimVec3 local_g_force;                                // multiples of |g|
    float steering, throttle, brake, handbrake, pitch, roll, yaw; // smoothed
    uint32_t flags;                                       // AGES_VEHICLE_TELEMETRY_*
};

// What happened in one step; Track C turns it into ages_vehicle_event.
struct SimStepEvents {
    int32_t from_gear, to_gear;     // equal when no gear change
    uint32_t contact_begin_mask;    // bit w = wheel w touched down
    uint32_t contact_end_mask;      // bit w = wheel w left the ground
    uint32_t slept, woke;           // 0 or 1
};

// The dynamic state: everything that changes during a drive. It is the
// rollback set the source replicates (wheel spin and angle, suspension
// history, engine speed) plus gear, input-smoothing, sleep and external-
// torque state. Plain data; Track C writes it into the state blob field by
// field (chunk VDYN, DESIGN section 7).
#define AGES_VEHICLE_SIM_SMOOTHING 10 // NUM_SUS_AVERAGING in the source

struct SimWheelDynamic {
    float omega;                    // rad/s
    float angular_position;         // rad
    float last_displacement;        // cm
    float last_spring_length;       // cm/s: last step's longitudinal ground speed (no spring length is read back)
    float averaged_length[AGES_VEHICLE_SIM_SMOOTHING]; // cm
    uint32_t averaging_count;
    uint32_t averaging_num;
    float external_drive_torque;    // N*m
    float external_brake_torque;    // N*m
    uint32_t in_contact;            // 0/1, for contact events
    uint32_t surface;               // last hit surface
};

struct SimDynamic {
    float engine_omega;             // rad/s
    int32_t current_gear;
    int32_t target_gear;
    float gear_change_time_left;    // s
    float smoothed[7];              // steering, throttle, brake, handbrake, pitch, roll, yaw
    float previous_raw_steering;    // wake on steering change
    SimVec3 last_local_velocity;    // cm/s, for local acceleration
    uint32_t sleep_counter;
    uint32_t asleep;                // 0/1
    uint32_t transmission_override; // 0 = setup, 1 = manual, 2 = automatic
    uint32_t wheel_count;
    SimWheelDynamic wheels[AGES_VEHICLE_MAX_WHEELS];
};

// All library memory comes from the host allocator (ARCHITECTURE section 4).
// Track C implements these in src/ over ages_host_api; Track B uses them for
// VehicleSim::Impl and its arrays (only in configure()).
void* sim_alloc(uint64_t bytes, uint64_t align);
void sim_free(void* p);

// One vehicle's simulation. Track B implements it in epic/sim/. No method
// allocates after configure(); step methods are safe to call from a RANGE
// job for different vehicles at once (no shared mutable state).
class VehicleSim {
public:
    VehicleSim();
    ~VehicleSim();
    VehicleSim(const VehicleSim&) = delete;
    VehicleSim& operator=(const VehicleSim&) = delete;

    // `desc` has its geometric fields already in the vehicle sim frame and
    // centimetres (positions, offsets, axes, radii, widths, travels); every
    // other field is as documented in ages_vehicle.h (SI). Validates and
    // builds the part configs. keep_dynamic: carry the dynamic state over
    // when the wheel count is unchanged (vehicle_set_desc). Returns AGES_OK,
    // AGES_ERR_INVALID_ARG or AGES_ERR_OUT_OF_MEMORY. MAIN only.
    ages_result configure(const ages_vehicle_desc& desc, bool keep_dynamic);

    uint32_t wheel_count() const;

    // Step, in this order for each vehicle:
    //   begin(dt, gravity, body, input)  -> capture, input smoothing, gear requests
    //   queries(out[wheel_count])        -> wheel traces
    //   simulate(hits, forces, wheels)   -> the source's UpdateSimulation and
    //                                       FillOutputState; sleep counting
    //   events()                          -> what changed this step
    // gravity is in the world sim frame (cm/s^2). `wheels` may be null.
    void begin(float dt, const SimVec3& gravity, const SimBody& body, const SimInput& input);
    void queries(SimQuery* out) const;
    void simulate(const SimHit* hits, SimForces* out_forces, SimWheelOut* out_wheels);
    SimStepEvents events() const;

    void telemetry(SimTelemetry* out) const;
    void wheels(SimWheelOut* out) const;      // last step's outputs

    void reset();                              // vehicle_reset
    void set_external_torques(const float* drive_nm, const float* brake_nm); // null = zeros
    void save(SimDynamic* out) const;
    // Validates ranges (gear within the setup, counts, finite floats).
    ages_result load(const SimDynamic& in);

private:
    struct Impl;
    Impl* impl_;
};

// Defaults for desc_defaults (Track B; values in DESIGN section 4.3, in ABI
// units). Returns AGES_ERR_INVALID_ARG for an unknown kind or wrong size.
ages_result sim_desc_defaults(int32_t kind, void* out, uint32_t out_size);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_SIM_HPP
