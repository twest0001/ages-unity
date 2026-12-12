// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/AerofoilSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/aerofoil.hpp"

namespace ages {
namespace vehicle {

Aerofoil::Aerofoil(const AerofoilConfig* SetupIn)
    : VehicleSystem<AerofoilConfig>(SetupIn)
{
    CurrentAirDensity = RealWorldConsts::AirDensity();
}

float Aerofoil::CalcAngleOfAttackDegrees(const SimVec3& UpAxis, const SimVec3& InAirflowVector) const
{
    return RadToDeg(asin(dot(UpAxis, InAirflowVector)));
}

float Aerofoil::CalcLiftCoefficient(float InAngleOfAttack, float InControlSurfaceAngle) const
{
    const float PeakValue = 2.0f; // the coefficient can typically reach this
    const float TotalAngle = InAngleOfAttack + InControlSurfaceAngle;

    if (abs(TotalAngle) > (Setup().StallAngle * 2.0f)) {
        return 0.0f;
    }
    return sin(TotalAngle * (kPi * 0.5f) / Setup().StallAngle) * PeakValue;
}

float Aerofoil::CalcDragCoefficient(float InAngleOfAttack, float InControlSurfaceAngle) const
{
    if (InAngleOfAttack > 90.f) {
        InAngleOfAttack = 180.f - InAngleOfAttack;
    }
    if (InAngleOfAttack < -90.f) {
        InAngleOfAttack = -180.f - InAngleOfAttack;
    }
    const float Value = (InAngleOfAttack + InControlSurfaceAngle) / (Setup().StallAngle + abs(InControlSurfaceAngle));
    return (0.05f + Value * Value);
}

float Aerofoil::CalcCentreOfLift() const
{
    // moves backwards past the stall angle
    if (AngleOfAttack > Setup().StallAngle) {
        return (AngleOfAttack - Setup().StallAngle) * 10.0f + 20.0f;
    }
    // and forwards below it
    return (Setup().StallAngle - AngleOfAttack) * 20.0f / Setup().StallAngle + 20.0f;
}

float Aerofoil::CalcDynamicPressure(float VelocitySqr, float InAltitude) const
{
    (void)InAltitude; // the source's altitude ceiling is commented out
    return 0.5f * CurrentAirDensity * VelocitySqr;
}

SimVec3 Aerofoil::GetCenterOfLiftOffset() const
{
    float X = 0.0f;
    if (Setup().Type == EAerofoilType::Wing) {
        X = (CalcCentreOfLift() - 50.0f) / 100.0f;
    }
    return Setup().Offset + vec3(X, 0.0f, 0.0f);
}

SimVec3 Aerofoil::GetForce(const SimPose& BodyTransform, const SimVec3& v, float Altitude, float DeltaTime)
{
    (void)BodyTransform;
    (void)DeltaTime;
    SimVec3 Force = zero_vector();

    const float AirflowMagnitudeSqr = size_squared(v);

    // lift needs airflow over the aerofoil
    if (abs(AirflowMagnitudeSqr) < kSmallNumber) {
        return Force;
    }

    // airflow is opposite the direction of travel
    AirflowNormal = -v;
    normalize(AirflowNormal);

    AngleOfAttack = CalcAngleOfAttackDegrees(Setup().UpAxis, AirflowNormal);

    // camber and control surface lumped together
    const float TotalControlAngle = ControlSurfaceAngle + Setup().Camber;

    // dynamic pressure from speed and altitude
    const float Common = Setup().Area * CalcDynamicPressure(AirflowMagnitudeSqr, Altitude);

    const float LiftCoef = CalcLiftCoefficient(AngleOfAttack, TotalControlAngle) * Setup().LiftMultiplier;
    const float DragCoef = CalcDragCoefficient(AngleOfAttack, TotalControlAngle) * Setup().DragMultiplier;

    Force = Setup().UpAxis * (Common * LiftCoef) + AirflowNormal * (Common * DragCoef);
    return Force;
}

} // namespace vehicle
} // namespace ages
