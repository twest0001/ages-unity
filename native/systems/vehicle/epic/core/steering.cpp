// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/SteeringSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/steering.hpp"

namespace ages {
namespace vehicle {

void AckermannSim::CalculateAkermannAngle(float Input, float& OutSteerLeft, float& OutSteerRight)
{
    SteeringUtility::CalculateAkermannAngle(true, Input * SteerInputScaling, C2, R1, R2, OutSteerLeft, LeftRodPt,
                                            LeftPivot);
    SteeringUtility::CalculateAkermannAngle(false, Input * SteerInputScaling, C2, R1, R2, OutSteerRight, RightRodPt,
                                            RightPivot);
    OutSteerLeft -= RestAngle;
    OutSteerRight -= RestAngle;
}

void AckermannSim::GetRightHingeLocations(Vec2& OutC1, Vec2& OutP, Vec2& OutC2) const
{
    OutC1 = RightRodPt;
    OutP = RightPivot;
    OutC2 = C2;
}

void AckermannSim::GetLeftHingeLocations(Vec2& OutC1, Vec2& OutP, Vec2& OutC2) const
{
    OutC1 = LeftRodPt;
    OutP = LeftPivot;
    OutC2 = C2;
    OutC1.X = -OutC1.X;
    OutP.X = -OutP.X;
    OutC2.X = -OutC2.X;
}

AckermannSim::AckermannSim(const SteeringConfig* SetupIn)
    : VehicleSystem<SteeringConfig>(SetupIn)
{
    const float TrackWidth = Setup().TrackWidth;
    const float WheelBase = Setup().WheelBase;

    const float Beta = SteeringUtility::CalculateBetaDegrees(TrackWidth, WheelBase);

    SteeringUtility::CalcJointPositions(TrackWidth, Beta, TrackWidth / 8.f, C1, R1, C2, R2);

    SteeringUtility::CalculateAkermannAngle(false, 0.0f, C2, R1, R2, RestAngle, LeftRodPt, RightPivot);

    SteerInputScaling = 10.0f;

    float SteerLHS;
    float SteerRHS;
    CalculateAkermannAngle(1.0f, SteerLHS, SteerRHS);

    MaxAckermanAngle = max(abs(SteerLHS), abs(SteerRHS));
}

} // namespace vehicle
} // namespace ages
