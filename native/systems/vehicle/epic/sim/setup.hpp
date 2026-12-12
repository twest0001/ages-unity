// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosWheeledVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosWheeledVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleWheel.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleWheel.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleMovementComponent.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_VEHICLE_SIM_SETUP_HPP
#define AGES_VEHICLE_SIM_SETUP_HPP

#include <cstdint>

#include "epic/core/simple_vehicle.hpp"
#include "epic/sim/vehicle_input.hpp"
#include "src/vehicle_sim.hpp"

namespace ages {
namespace vehicle {

// Everything configure() builds from a desc: the static configs the part sims
// point at. Geometry is in the vehicle sim frame (cm); tuning is converted to
// the source's internal units.
struct VehicleSetup {
    uint32_t wheel_count = 0;
    uint32_t aerofoil_count = 0;
    uint32_t thruster_count = 0;

    WheelConfig wheels[AGES_VEHICLE_MAX_WHEELS];
    SuspensionConfig suspension[AGES_VEHICLE_MAX_WHEELS];
    float rollbar_scaling[AGES_VEHICLE_MAX_WHEELS] = {};

    bool bSuspensionEnabled = true;
    bool bMechanicalSimEnabled = true;
    bool bWheelFrictionEnabled = true;
    bool bLegacyWheelFrictionPosition = false;

    EngineConfig engine;
    TransmissionConfig transmission;
    ETransmissionType transmission_type = ETransmissionType::Automatic; // as set up, before overrides
    DifferentialConfig differential;
    SteeringConfig steering;
    AerodynamicsConfig aerodynamics;
    AerofoilConfig aerofoils[AGES_VEHICLE_MAX_AEROFOILS];
    ThrustConfig thrusters[AGES_VEHICLE_MAX_THRUSTERS];
    TorqueControlConfig torque_control;
    TargetRotationControlConfig target_rotation;
    StabilizeControlConfig stabilize;

    InputConfig input;
    float SleepThreshold = 10.0f; // cm/s
    float SleepSlopeLimit = 0.866f;
    bool bSleepDisabled = false;
};

// AGES_OK or AGES_ERR_INVALID_ARG; never reads past a count or a null pointer.
ages_result ValidateDesc(const ages_vehicle_desc& desc);

// Fill*Setup. `desc` must have passed ValidateDesc.
void FillVehicleSetup(const ages_vehicle_desc& desc, VehicleSetup& setup);

// SetupVehicle: builds the part sims, wheel engine flags, torque split and axles
// over `setup`, which must outlive `vehicle`.
void SetupVehicle(VehicleSetup& setup, WheeledVehicle& vehicle);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_SIM_SETUP_HPP
