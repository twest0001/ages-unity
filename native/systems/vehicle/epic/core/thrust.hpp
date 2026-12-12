// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/ThrustSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A thruster along a fixed axis, scaled by throttle.
#ifndef AGES_VEHICLE_CORE_THRUST_HPP
#define AGES_VEHICLE_CORE_THRUST_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

enum class EThrustType : int32_t { Fixed = 0, Wing, Rudder, Elevator, HelicopterRotor };
static_assert(static_cast<int32_t>(EThrustType::Fixed) == AGES_VEHICLE_THRUSTER_FIXED, "thruster");
static_assert(static_cast<int32_t>(EThrustType::Wing) == AGES_VEHICLE_THRUSTER_WING, "thruster");
static_assert(static_cast<int32_t>(EThrustType::Rudder) == AGES_VEHICLE_THRUSTER_RUDDER, "thruster");
static_assert(static_cast<int32_t>(EThrustType::Elevator) == AGES_VEHICLE_THRUSTER_ELEVATOR, "thruster");
static_assert(static_cast<int32_t>(EThrustType::HelicopterRotor) == AGES_VEHICLE_THRUSTER_HELICOPTER_ROTOR,
              "thruster");

struct ThrustConfig {
    EThrustType Type = EThrustType::Fixed;
    SimVec3 Offset = {0.f, 0.f, 0.f}; // [cm]
    SimVec3 Axis = {1.f, 0.f, 0.f};
    // The source's Curve array is never read and is not ported.
    float MaxSpeed = 0.f;
    float MaxThrustForce = 0.f;
    float MaxControlAngle = 0.f;
};

class ThrustSim : public VehicleSystem<ThrustConfig> {
public:
    ThrustSim() = default;
    explicit ThrustSim(const ThrustConfig* SetupIn) : VehicleSystem<ThrustConfig>(SetupIn) {}

    void SetThrottle(float InThrottle) { ThrottlePosition = clamp(InThrottle, -1.f, 1.f); }
    void SetPitch(float InPitch) { Pitch = -clamp(InPitch, -1.f, 1.f) * Setup().MaxControlAngle; }
    void SetRoll(float InRoll) { Roll = clamp(InRoll, -1.f, 1.f) * Setup().MaxControlAngle; }
    void SetYaw(float InYaw) { Yaw = clamp(InYaw, -1.f, 1.f) * Setup().MaxControlAngle; }
    void SetWorldVelocity(const SimVec3& InVelocity) { WorldVelocity = InVelocity; }

    const SimVec3& GetThrustForce() const { return ThrustForce; }
    const SimVec3& GetThrustDirection() const { return ThrustDirection; }
    SimVec3 GetThrustLocation() const { return Setup().Offset; }

    void Simulate(float DeltaTime);

protected:
    float ThrottlePosition = 0.f;
    SimVec3 ThrustForce = {0.f, 0.f, 0.f};
    SimVec3 ThrustDirection = {0.f, 0.f, 0.f};
    bool ThrusterStarted = false;
    SimVec3 WorldVelocity = {0.f, 0.f, 0.f};
    float Pitch = 0.f;
    float Roll = 0.f;
    float Yaw = 0.f;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_THRUST_HPP
