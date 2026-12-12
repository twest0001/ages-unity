// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/ThrustSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/thrust.hpp"

namespace ages {
namespace vehicle {

void ThrustSim::Simulate(float DeltaTime)
{
    (void)DeltaTime;
    // the source's control-surface rotation of the axis is commented out
    ThrustDirection = Setup().Axis;
    ThrustForce = ThrustDirection * (ThrottlePosition * Setup().MaxThrustForce);
}

} // namespace vehicle
} // namespace ages
