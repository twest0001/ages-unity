// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/SimpleVehicle.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The parts of one wheeled vehicle. AGES: fixed-capacity arrays sized by
// AGES_VEHICLE_MAX_* replace the source's dynamic arrays, and the virtual
// interface base is dropped. Every part points at a setup the owner keeps alive
// at a stable address.
#ifndef AGES_VEHICLE_CORE_SIMPLE_VEHICLE_HPP
#define AGES_VEHICLE_CORE_SIMPLE_VEHICLE_HPP

#include "epic/core/aerodynamics.hpp"
#include "epic/core/aerofoil.hpp"
#include "epic/core/arcade.hpp"
#include "epic/core/engine.hpp"
#include "epic/core/steering.hpp"
#include "epic/core/suspension.hpp"
#include "epic/core/thrust.hpp"
#include "epic/core/transmission.hpp"
#include "epic/core/wheel.hpp"

namespace ages {
namespace vehicle {

class WheeledVehicle {
public:
    bool IsValid() const { return Transmission.Num() == 1 && Engine.Num() == 1 && Aerodynamics.Num() == 1; }

    EngineSim& GetEngine() { return Engine[0]; }
    bool HasEngine() const { return Engine.Num() > 0; }
    bool HasTransmission() const { return Transmission.Num() > 0; }
    bool HasTorqueControlSetup() const { return TorqueControlSims.Num() > 0; }
    bool HasTargetRotationControlSetup() const { return TargetRotationControlSims.Num() > 0; }
    bool HasStabilizeControlSetup() const { return StabilizeControlSims.Num() > 0; }

    TransmissionSim& GetTransmission() { return Transmission[0]; }
    DifferentialSim& GetDifferential() { return Differential[0]; }
    WheelSim& GetWheel(int32_t WheelIdx) { return Wheels[WheelIdx]; }
    SuspensionSim& GetSuspension(int32_t WheelIdx) { return Suspension[WheelIdx]; }
    SteeringSim& GetSteering() { return Steering[0]; }
    AerodynamicsSim& GetAerodynamics() { return Aerodynamics[0]; }
    Aerofoil& GetAerofoil(int32_t AerofoilIdx) { return Aerofoils[AerofoilIdx]; }
    ThrustSim& GetThruster(int32_t ThrusterIdx) { return Thrusters[ThrusterIdx]; }
    // AGES: the source names these arrays like their element types.
    TorqueControlSim& GetTorqueControl() { return TorqueControlSims[0]; }
    TargetRotationControlSim& GetTargetRotationControl() { return TargetRotationControlSims[0]; }
    StabilizeControlSim& GetStabilizeControl() { return StabilizeControlSims[0]; }

    const FixedArray<AxleSim, AGES_VEHICLE_MAX_WHEELS>& GetAxles() const { return Axles; }

    FixedArray<EngineSim, 1> Engine;
    FixedArray<TransmissionSim, 1> Transmission;
    FixedArray<DifferentialSim, 1> Differential;
    FixedArray<WheelSim, AGES_VEHICLE_MAX_WHEELS> Wheels;
    FixedArray<SuspensionSim, AGES_VEHICLE_MAX_WHEELS> Suspension;
    FixedArray<SteeringSim, 1> Steering;
    FixedArray<AerodynamicsSim, 1> Aerodynamics;
    FixedArray<Aerofoil, AGES_VEHICLE_MAX_AEROFOILS> Aerofoils;
    FixedArray<ThrustSim, AGES_VEHICLE_MAX_THRUSTERS> Thrusters;
    FixedArray<AxleSim, AGES_VEHICLE_MAX_WHEELS> Axles;

    FixedArray<TorqueControlSim, 1> TorqueControlSims;
    FixedArray<TargetRotationControlSim, 1> TargetRotationControlSims;
    FixedArray<StabilizeControlSim, 1> StabilizeControlSims;

    bool bSuspensionEnabled = true;
    bool bMechanicalSimEnabled = true;
    bool bWheelFrictionEnabled = true;
    uint32_t NumDrivenWheels = 0;
    bool bLegacyWheelFrictionPosition = false;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_SIMPLE_VEHICLE_HPP
