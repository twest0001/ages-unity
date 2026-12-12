// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/DeferredForces.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_VEHICLE_SIM_DEFERRED_FORCES_HPP
#define AGES_VEHICLE_SIM_DEFERRED_FORCES_HPP

#include "src/vehicle_sim.hpp"

namespace ages {
namespace vehicle {

// AGES: the source queues records and applies them to the chassis particle
// after the step. Here each record is applied straight away into one net
// result, in the order the sim adds them: force at the centre of mass, torque
// about it, and angular acceleration for the acceleration-change torques (the
// source multiplies those by the particle's inertia, which the host owns).
class DeferredForces {
public:
    // Clears the result for a new step. `mass` is the chassis mass, `dt` turns
    // impulses into forces over the step.
    void Begin(const SimVec3& world_com, float mass, float dt);

    void AddForce(const SimVec3& Force, bool bAccelChange = false);
    void AddForceAtPosition(const SimVec3& Force, const SimVec3& Position);
    void AddTorqueInRadians(const SimVec3& Torque, bool bAccelChange = false);
    void AddImpulse(const SimVec3& Impulse, bool bVelChange);
    void AddImpulseAtPosition(const SimVec3& Impulse, const SimVec3& Position);

    const SimForces& Net() const { return Result; }

private:
    SimForces Result = {};
    SimVec3 COM = {};
    float Mass = 0.0f;
    float InvDt = 0.0f;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_SIM_DEFERRED_FORCES_HPP
