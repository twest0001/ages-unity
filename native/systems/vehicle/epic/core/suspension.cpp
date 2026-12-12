// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/SuspensionSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/suspension.hpp"

namespace ages {
namespace vehicle {

float SuspensionSim::GetSpringLength()
{
    if (Setup().SuspensionSmoothing) {
        // smooths the wheel's up and down when it runs over uneven ground
        const float NewValue = SpringDisplacement - Setup().MaxLength;

        if (AveragingNum < Setup().SuspensionSmoothing) {
            AveragingNum++;
        }

        AveragingLength[AveragingCount++] = NewValue;

        if (AveragingCount >= Setup().SuspensionSmoothing) {
            AveragingCount = 0;
        }

        float Total = 0.0f;
        for (int32_t i = 0; i < AveragingNum; i++) {
            Total += AveragingLength[i];
        }
        return Total / static_cast<float>(AveragingNum);
    }
    return SpringDisplacement - Setup().MaxLength;
}

void SuspensionSim::Simulate(float DeltaTime)
{
    const float Damping =
        (SpringDisplacement < LastDisplacement) ? Setup().CompressionDamping : Setup().ReboundDamping;
    const float SpringSpeed = (LastDisplacement - SpringDisplacement) / DeltaTime;

    const float StiffnessForce = SpringDisplacement * Setup().SpringRate;
    const float DampingForce = SpringSpeed * Damping;
    SuspensionForce = StiffnessForce - DampingForce;
    LastDisplacement = SpringDisplacement;
}

} // namespace vehicle
} // namespace ages
