// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosWheeledVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosWheeledVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/VehicleAnimationInstance.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The per-step wheeled vehicle simulation. AGES: one plain struct holds what
// the source spreads over the vehicle state, the wheel state and the
// simulation object; forces go into DeferredForces instead of a physics body.
#ifndef AGES_VEHICLE_SIM_WHEELED_SIMULATION_HPP
#define AGES_VEHICLE_SIM_WHEELED_SIMULATION_HPP

#include <cstdint>

#include "epic/sim/deferred_forces.hpp"
#include "epic/sim/setup.hpp"

namespace ages {
namespace vehicle {

// FVehicleState.
struct VehicleState {
    SimPose world = {{0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f}};
    SimVec3 velocity = {};
    SimVec3 angular_velocity = {};
    SimVec3 com = {};       // world
    SimVec3 local_com = {}; // vehicle frame
    SimVec3 up = {0.f, 0.f, 1.f};
    SimVec3 forward = {1.f, 0.f, 0.f};
    SimVec3 right = {0.f, 1.f, 0.f};
    SimVec3 local_velocity = {};
    SimVec3 local_acceleration = {};
    SimVec3 local_g_force = {};
    SimVec3 last_local_velocity = {};
    float forward_speed = 0.f;
    float forwards_acceleration = 0.f;
    float mass = 0.f;
    bool bVehicleInAir = true;
    bool bAllWheelsOnGround = false;
};

// FWheelState for one wheel, with its trace and result.
struct WheelState {
    SimVec3 world_location = {};
    SimVec3 world_velocity = {};
    SimVec3 local_velocity = {};
    SuspensionTrace trace;
    SimHit hit = {};
    bool bBlockingHit = false;
    SimVec3 contact_force = {}; // world, suspension plus friction this step
};

struct WheeledSimulation {
    VehicleSetup setup;
    WheeledVehicle vehicle; // points into setup
    VehicleState state;
    WheelState wheels[AGES_VEHICLE_MAX_WHEELS];
    uint8_t sweep_shape[AGES_VEHICLE_MAX_WHEELS] = {};
    float external_drive_torque[AGES_VEHICLE_MAX_WHEELS] = {}; // N*m
    float external_brake_torque[AGES_VEHICLE_MAX_WHEELS] = {}; // N*m
    DeferredForces forces;

    // FVehicleState::CaptureState. gravity_z is negative for gravity down.
    void CaptureState(const SimBody& body, float gravity_z, float DeltaTime);
    // FWheelState::CaptureState and the trace placement, for every wheel.
    void CaptureWheelStates();
    // SetupSuspension: sprung masses, damping and resting force from the
    // current mass and centre of mass.
    void SetupSuspension(float gravity_z);
    // The trace of one wheel as the host should run it.
    SimQuery Query(uint32_t WheelIdx) const;
    // Takes the trace results: wheel contact and the in-air state.
    void TakeHits(const SimHit* hits);

    void ApplyInput(const ControlInputs& Inputs);
    // Aerodynamics, aerofoils, thrusters, arcade assists, mechanical sim,
    // suspension, steering, friction, in that order.
    void UpdateSimulation(float DeltaTime, const ControlInputs& Inputs);
    // Writes one SimWheelOut per wheel. Call once per step: it advances the
    // suspension offset smoothing.
    void FillOutputState(SimWheelOut* out);

private:
    void ApplyAerodynamics();
    void ApplyAerofoilForces(float DeltaTime);
    void ApplyThrustForces(float DeltaTime);
    void ApplyTorqueControl(float DeltaTime, const ControlInputs& Inputs);
    bool IsWheelSpinning() const;
    void ProcessMechanicalSimulation(float DeltaTime);
    void ApplySuspensionForces(float DeltaTime);
    void ProcessSteering(const ControlInputs& Inputs);
    void ApplyWheelFrictionForces(float DeltaTime);
    SimVec3 VelocityAtPoint(const SimVec3& WorldPoint) const;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_SIM_WHEELED_SIMULATION_HPP
