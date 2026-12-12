// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/DeferredForces.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/DeferredForces.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/sim/deferred_forces.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace vehicle {

void DeferredForces::Begin(const SimVec3& world_com, float mass, float dt)
{
    Result = SimForces{};
    COM = world_com;
    Mass = mass;
    InvDt = dt > 0.0f ? 1.0f / dt : 0.0f;
}

void DeferredForces::AddForce(const SimVec3& Force, bool bAccelChange)
{
    Result.force = dmath::add(Result.force, bAccelChange ? dmath::scale(Force, Mass) : Force);
}

void DeferredForces::AddForceAtPosition(const SimVec3& Force, const SimVec3& Position)
{
    const SimVec3 WorldTorque = dmath::cross(dmath::sub(Position, COM), Force);
    Result.force = dmath::add(Result.force, Force);
    Result.torque = dmath::add(Result.torque, WorldTorque);
}

void DeferredForces::AddTorqueInRadians(const SimVec3& Torque, bool bAccelChange)
{
    if (bAccelChange)
    {
        Result.angular_acceleration = dmath::add(Result.angular_acceleration, Torque);
    }
    else
    {
        Result.torque = dmath::add(Result.torque, Torque);
    }
}

// AGES: an impulse becomes a force over the step, which gives the same change
// of velocity. Nothing in the step adds impulses today.
void DeferredForces::AddImpulse(const SimVec3& Impulse, bool bVelChange)
{
    AddForce(dmath::scale(bVelChange ? dmath::scale(Impulse, Mass) : Impulse, InvDt));
}

void DeferredForces::AddImpulseAtPosition(const SimVec3& Impulse, const SimVec3& Position)
{
    AddForceAtPosition(dmath::scale(Impulse, InvDt), Position);
}

} // namespace vehicle
} // namespace ages
