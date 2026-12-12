// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/AerodynamicsSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/aerodynamics.hpp"

namespace ages {
namespace vehicle {

AerodynamicsSim::AerodynamicsSim(const AerodynamicsConfig* SetupIn)
    : VehicleSystem<AerodynamicsConfig>(SetupIn)
{
    DownforceCoefficient = SetupIn->DownforceCoefficient;
    DragCoefficient = SetupIn->DragCoefficient;
    DensityOfMedium = RealWorldConsts::AirDensity();
    // pre-calculate static values
    EffectiveDragConstant = 0.5f * Setup().AreaMetresSquared * DragCoefficient;
    EffectiveLiftConstant = 0.5f * Setup().AreaMetresSquared * DownforceCoefficient;
}

SimVec3 AerodynamicsSim::GetCombinedForces(float VelocityIn) const
{
    // forces opposite the velocity
    const float Sign = (VelocityIn < 0.0f) ? 1.0f : -1.0f;
    const float CommonSum = DensityOfMedium * VelocityIn * VelocityIn * Sign;
    return vec3(EffectiveDragConstant * CommonSum, 0.f, EffectiveLiftConstant * CommonSum);
}

} // namespace vehicle
} // namespace ages
