// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/WheelSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/wheel.hpp"

namespace ages {
namespace vehicle {

WheelSim::WheelSim(const WheelConfig* SetupIn)
    : VehicleSystem<WheelConfig>(SetupIn)
{
    BrakeEnabled = SetupIn->BrakeEnabled;
    HandbrakeEnabled = SetupIn->HandbrakeEnabled;
    SteeringEnabled = SetupIn->SteeringEnabled;
    EngineEnabled = SetupIn->EngineEnabled;
    TractionControlEnabled = SetupIn->TractionControlEnabled;
    ABSEnabled = SetupIn->ABSEnabled;
    FrictionMultiplier = SetupIn->FrictionMultiplier;
    LateralSlipGraphMultiplier = SetupIn->LateralSlipGraphMultiplier;
    CorneringStiffness = SetupIn->CorneringStiffness;
    MaxSteeringAngle = static_cast<float>(SetupIn->MaxSteeringAngle);
    MaxBrakeTorque = SetupIn->MaxBrakeTorque;
    HandbrakeTorque = SetupIn->HandbrakeTorque;
    ExternalTorqueCombineMethod = SetupIn->ExternalTorqueCombineMethod;
    Re = SetupIn->WheelRadius;
    Inertia = 0.5f * SetupIn->WheelMass * SetupIn->WheelRadius * SetupIn->WheelRadius;
    SurfaceFriction = 1.f;
}

void WheelSim::Simulate(float DeltaTime)
{
    const float K = 0.4f;
    const float TractionControlAndABSScaling = 0.98f; // how close to perfection the system works

    // X is the longitudinal direction, Y lateral
    SlipAngle = VehicleUtility::CalculateSlipAngle(GroundVelocityVector.y, GroundVelocityVector.x);

    if (ExternalTorqueCombineMethod == WheelConfig::Override) {
        // set and forget or per frame torque override
        DriveTorque = ExternalDriveTorque;
        BrakeTorque = ExternalBrakeTorque;
    } else if (ExternalTorqueCombineMethod == WheelConfig::Additive) {
        // per frame torque added to engine torque
        DriveTorque += ExternalDriveTorque;
        BrakeTorque += ExternalBrakeTorque;
        ExternalDriveTorque = 0.0f;
        ExternalBrakeTorque = 0.0f;
    }

    // Torque to force needs the real wheel radius.
    const float SafeRe = max(Re, kKindaSmallNumber);
    AppliedLinearDriveForce = DriveTorque / SafeRe;
    AppliedLinearBrakeForce = BrakeTorque / SafeRe;

    // the longitudinal multiplier affects brake and steering equally
    AvailableGrip = ForceIntoSurface * SurfaceFriction * FrictionMultiplier;

    float FinalLongitudinalForce = 0.f;
    float ExcessTorque = 0.0f;
    float FinalLateralForce = 0.f;
    const float ABSGripThresholdSpeed = 5.0f;

    // currently just letting the brake override the throttle
    const bool Braking = BrakeTorque > abs(DriveTorque);
    bool WheelLocked = false;
    float SlipOmega = 0.0f;
    bABSActivated = false;

    // are we actually touching the ground
    if (ForceIntoSurface > kSmallNumber) {
        // ABS limiting brake force to the grip available
        if (ABSEnabled && Braking && abs(AppliedLinearBrakeForce) > AvailableGrip) {
            if ((Braking && ABSEnabled) || (!Braking && TractionControlEnabled)) {
                const float Sign = (AppliedLinearBrakeForce > 0.0f) ? 1.0f : -1.0f;
                AppliedLinearBrakeForce = AvailableGrip * TractionControlAndABSScaling * Sign;
                if (abs(GroundVelocityVector.x) > ABSGripThresholdSpeed) {
                    bABSActivated = true;
                }
            }
        }

        if (abs(AppliedLinearDriveForce) > AvailableGrip) {
            const float SignTorque = AppliedLinearDriveForce < 0.0f ? -1.0f : 1.0f;
            ExcessTorque = (abs(AppliedLinearDriveForce) - AvailableGrip) * SafeRe * SignTorque;

            // traction control limiting drive force to the grip available
            if (TractionControlEnabled && !Braking) {
                const float Sign = (AppliedLinearDriveForce > 0.0f) ? 1.0f : -1.0f;
                AppliedLinearDriveForce = AvailableGrip * TractionControlAndABSScaling * Sign;
            }
        }

        if (Braking) {
            // braking opposes the current direction of travel, and never applies
            // more force than stops the wheel this step
            const float ForceRequiredToBringToStop = MassPerWheel * K * (GroundVelocityVector.x) / DeltaTime;
            FinalLongitudinalForce = AppliedLinearBrakeForce;
            FinalLongitudinalForce =
                clamp(FinalLongitudinalForce, -abs(ForceRequiredToBringToStop), abs(ForceRequiredToBringToStop));
            if (GroundVelocityVector.x > 0.0f) {
                FinalLongitudinalForce = -FinalLongitudinalForce;
            }
        } else {
            FinalLongitudinalForce = AppliedLinearDriveForce;
        }

        const float ForceRequiredToBringToStop = -(MassPerWheel * K * GroundVelocityVector.y) / DeltaTime;

        // use slip angle to generate a sideways force
        if (Setup().LateralSlipGraph.IsEmpty()) {
            // AGES: kept as in 5.9: the source clamps the angle to 8 degrees
            // into an unused variable, so the force uses the unclipped angle.
            FinalLateralForce = abs(SlipAngle) * CorneringStiffness;
        } else {
            FinalLateralForce = Setup().LateralSlipGraph.EvaluateY(RadToDeg(SlipAngle)) * LateralSlipGraphMultiplier;
        }

        if (FinalLateralForce > abs(ForceRequiredToBringToStop)) {
            FinalLateralForce = abs(ForceRequiredToBringToStop);
        }
        if (GroundVelocityVector.y > 0.0f) {
            FinalLateralForce = -FinalLateralForce;
        }

        // friction circle
        InputForces.x = FinalLongitudinalForce;
        InputForces.y = FinalLateralForce;

        const float LengthSquared =
            FinalLongitudinalForce * FinalLongitudinalForce + FinalLateralForce * FinalLateralForce;
        bClipping = false;
        if (LengthSquared > 0.05f) {
            const float Length = sqrt(LengthSquared);
            const float Clip = AvailableGrip / Length;
            if (Clip < 1.0f) {
                if (Braking && !bEngineBraking) {
                    WheelLocked = true;
                }
                bClipping = true;
                FinalLongitudinalForce *= Clip;
                FinalLateralForce *= Clip;

                FinalLongitudinalForce *= Setup().SideSlipModifier;
                FinalLateralForce *= Setup().SideSlipModifier;
            }
        }
    } else {
        // only add spin torque below the maximum spin rotation
        if (abs(Omega) < Setup().MaxSpinRotation) {
            ExcessTorque = DriveTorque;
        }
    }

    SlipOmega = ExcessTorque / Inertia * DeltaTime;
    SlipOmega = clamp(SlipOmega, -Setup().MaxSpinRotation, Setup().MaxSpinRotation);

    if (WheelLocked) {
        Omega *= 0.9f; // velocity reduced quickly
    } else {
        if (bInContact) {
            const float GroundOmega = GroundVelocityVector.x / max(Re, kKindaSmallNumber);
            Omega += ((GroundOmega - Omega + SlipOmega));
        } else {
            Omega += SlipOmega;
        }
    }

    // wheel angular position integrated
    AngularPosition += Omega * DeltaTime;

    // wrap around
    float IntegerPart = 0.f;
    AngularPosition = modf(AngularPosition / kTwoPi, &IntegerPart) * kTwoPi;

    if (!bInContact) {
        ForceFromFriction = zero_vector();
    } else {
        ForceFromFriction.x = FinalLongitudinalForce;
        ForceFromFriction.y = FinalLateralForce;
    }
}

} // namespace vehicle
} // namespace ages
