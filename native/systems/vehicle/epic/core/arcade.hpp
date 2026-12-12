// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/ArcadeSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Arcade assist setups. The assists themselves act on the body in the per-step
// simulation; these parts only carry their setups.
#ifndef AGES_VEHICLE_CORE_ARCADE_HPP
#define AGES_VEHICLE_CORE_ARCADE_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

struct TorqueControlConfig {
    bool Enabled = false;
    float YawTorqueScaling = 0.0f;
    float YawFromSteering = 0.0f;
    float YawFromRollTorqueScaling = 0.0f;
    float PitchTorqueScaling = 0.0f;
    float RollTorqueScaling = 0.0f;
    float RollFromSteering = 0.0f;
    float RotationDamping = 0.02f;

    void InitDefaults() { *this = TorqueControlConfig(); }
};

struct TargetRotationControlConfig {
    bool Enabled = false;
    bool bRollVsSpeedEnabled = false;
    float RollControlScaling = 0.f;
    float RollMaxAngle = 0.f;
    float PitchControlScaling = 0.f;
    float PitchMaxAngle = 0.f;
    float RotationStiffness = 0.f;
    float RotationDamping = 0.2f;
    float MaxAccel = 0.f;
    float AutoCentreRollStrength = 0.f;
    float AutoCentrePitchStrength = 0.f;
    float AutoCentreYawStrength = 0.f;

    void InitDefaults() { *this = TargetRotationControlConfig(); }
};

struct StabilizeControlConfig {
    bool Enabled = false;
    float AltitudeHoldZ = 4.0f;
    float PositionHoldXY = 8.0f;

    void InitDefaults() { *this = StabilizeControlConfig(); }
};

struct ArcadeControlConfig {
    TorqueControlConfig TorqueControl;                  // direct torque from inputs
    TargetRotationControlConfig TargetRotationControl;  // spring toward a target attitude
    StabilizeControlConfig StabilizeControl;            // hold altitude and position
};

class TorqueControlSim : public VehicleSystem<TorqueControlConfig> {
public:
    TorqueControlSim() = default;
    explicit TorqueControlSim(const TorqueControlConfig* SetupIn) : VehicleSystem<TorqueControlConfig>(SetupIn) {}
};

class TargetRotationControlSim : public VehicleSystem<TargetRotationControlConfig> {
public:
    TargetRotationControlSim() = default;
    explicit TargetRotationControlSim(const TargetRotationControlConfig* SetupIn)
        : VehicleSystem<TargetRotationControlConfig>(SetupIn) {}
};

class StabilizeControlSim : public VehicleSystem<StabilizeControlConfig> {
public:
    StabilizeControlSim() = default;
    explicit StabilizeControlSim(const StabilizeControlConfig* SetupIn)
        : VehicleSystem<StabilizeControlConfig>(SetupIn) {}
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_ARCADE_HPP
