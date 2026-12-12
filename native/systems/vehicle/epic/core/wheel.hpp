// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/WheelSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Wheel and tyre model with axles. The source's tyre config (TireSystem.h) is
// not used by the wheel system, so nothing of it is ported.
#ifndef AGES_VEHICLE_CORE_WHEEL_HPP
#define AGES_VEHICLE_CORE_WHEEL_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

// Wheel setup data that does not change during simulation.
struct WheelConfig {
    enum EWheelDamageStatus { NONE, BUCKLED, FLAT, MISSING };
    enum EWheelSimulationStatus {
        ROLLING,  // wheel speed matches the vehicle ground speed
        SPINNING, // wheel speed faster than vehicle ground speed
        LOCKED    // wheel is locked and sliding over surface
    };
    enum EFrictionCombineMethod { Multiply, Average };
    enum EAxleType : uint8_t { UndefinedAxle = 0, Front, Rear };
    enum EExternalTorqueCombineMethod : uint8_t { None = 0, Override, Additive };

    SimVec3 Offset = {2.f, 1.f, 0.f};
    float WheelMass = 20.f;   // [kg]
    float WheelRadius = 30.f; // [cm]
    float WheelWidth = 20.f;  // [cm]

    // AGES: kept as in 5.9: an int, so a fractional authored angle truncates.
    int32_t MaxSteeringAngle = 70; // yaw angle of steering [degrees]

    float MaxBrakeTorque = 2000.f; // [N*m]
    float HandbrakeTorque = 1000.f;// [N*m]
    bool ABSEnabled = false;

    bool BrakeEnabled = true;
    bool HandbrakeEnabled = true;
    bool SteeringEnabled = true;
    bool EngineEnabled = false;
    bool TractionControlEnabled = false;
    float TorqueRatio = 0.f; // portion of torque going to this wheel (0->1)

    EAxleType AxleType = UndefinedAxle;
    EFrictionCombineMethod FrictionCombineMethod = Multiply;
    EExternalTorqueCombineMethod ExternalTorqueCombineMethod = None;

    float FrictionMultiplier = 2.0f;
    float LateralSlipGraphMultiplier = 1.0f;
    float CorneringStiffness = 1000.0f;
    float SideSlipModifier = 1.0f;

    float SlipThreshold = 20.0f; // [cm/s]
    float SkidThreshold = 20.0f; // [cm/s]

    Graph LateralSlipGraph; // x slip angle [degrees], y lateral force
    float MaxSpinRotation = 30.0f;
};

static_assert(static_cast<int32_t>(WheelConfig::UndefinedAxle) == AGES_VEHICLE_AXLE_UNDEFINED, "axle");
static_assert(static_cast<int32_t>(WheelConfig::Front) == AGES_VEHICLE_AXLE_FRONT, "axle");
static_assert(static_cast<int32_t>(WheelConfig::Rear) == AGES_VEHICLE_AXLE_REAR, "axle");
static_assert(static_cast<int32_t>(WheelConfig::None) == AGES_VEHICLE_TORQUE_COMBINE_NONE, "combine");
static_assert(static_cast<int32_t>(WheelConfig::Override) == AGES_VEHICLE_TORQUE_COMBINE_OVERRIDE, "combine");
static_assert(static_cast<int32_t>(WheelConfig::Additive) == AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE, "combine");

// Wheel instance data that changes during the simulation. Order each step:
// set the inputs, then Simulate, then read GetForceFromFriction.
class WheelSim : public VehicleSystem<WheelConfig> {
public:
    WheelSim() = default;
    explicit WheelSim(const WheelConfig* SetupIn);

    /* inputs */
    // The radius can change during simulation if desired.
    void SetWheelRadius(float NewRadius) { Re = NewRadius; }
    void SetAngularPosition(float PositionIn) { AngularPosition = PositionIn; }       // [rad]
    void SetAngularVelocity(float AngularVelocityIn) { Omega = AngularVelocityIn; }  // [rad/s]
    // Rotational speed matching a linear forward speed (cm/s).
    void SetMatchingSpeed(float LinearSpeedIn) { Omega = LinearSpeedIn / Re; }
    void SetBrakeTorque(float BrakeTorqueIn, bool bEngineBrakingIn = false)
    {
        BrakeTorque = BrakeTorqueIn;
        bEngineBraking = bEngineBrakingIn;
    }
    void SetDriveTorque(float EngineTorqueIn) { DriveTorque = EngineTorqueIn; }
    void SetTorqueCombineMethod(WheelConfig::EExternalTorqueCombineMethod InCombineMethod)
    {
        ExternalTorqueCombineMethod = InCombineMethod;
    }
    void SetBrakeTorqueOverride(float BrakeTorqueIn, bool bEngineBrakingIn = false)
    {
        ExternalBrakeTorque = BrakeTorqueIn;
        bEngineBraking = bEngineBrakingIn;
    }
    void SetDriveTorqueOverride(float EngineTorqueIn) { ExternalDriveTorque = EngineTorqueIn; }
    // Vehicle speed at the wheel, in wheel coords [cm/s].
    void SetVehicleGroundSpeed(const SimVec3& VIn) { GroundVelocityVector = VIn; }
    // Force pressing the wheel into the terrain, from the suspension.
    void SetWheelLoadForce(float WheelLoadForceIn)
    {
        ForceIntoSurface = WheelLoadForceIn;
        bInContact = ForceIntoSurface > kSmallNumber;
    }
    void SetSurfaceFriction(float InFriction) { SurfaceFriction = InFriction; }
    void SetOnGround(bool OnGround) { bInContact = OnGround; }
    void SetSteeringAngle(float InAngle) { SteeringAngle = InAngle; } // [degrees]
    void SetMaxOmega(float InMaxOmega) { MaxOmega = InMaxOmega; }
    void SetWheelIndex(uint32_t InIndex) { WheelIndex = InIndex; }
    void SetMassPerWheel(float VehicleMassPerWheel) { MassPerWheel = VehicleMassPerWheel; }

    /* outputs */
    // Friction available after the wheel slips, from a normalised slip value.
    static float GetNormalisedFrictionFromSlipAngle(float SlipIn)
    {
        VehicleUtility::ClampNormalRange(SlipIn);
        const float FunctionResult = 1.125f * (1.0f - exp(-20.0f * SlipIn)) - 0.25f * SlipIn;
        return max(0.0f, min(1.0f, FunctionResult));
    }

    SimVec3 GetForceFromFriction() const { return ForceFromFriction; }
    float GetEffectiveRadius() const { return Re; }              // [cm]
    float GetAngularPosition() const { return AngularPosition; } // [rad], in (-2pi, 2pi)
    float GetAngularVelocity() const { return Omega; }           // [rad/s]
    float GetWheelRPM() const { return OmegaToRPM(Omega); }
    bool InContact() const { return bInContact; }
    bool IsSlipping() const { return abs(GetSlipMagnitude()) > Setup().SlipThreshold; }
    bool IsSkidding() const { return abs(GetSkidMagnitude()) > Setup().SkidThreshold; }
    bool IsABSActivated() const { return bABSActivated; }
    float GetSteeringAngle() const { return SteeringAngle; }
    float GetNormalizedLongitudinalSlip() const { return Sx; }
    float GetNormalizedLateralSlip() const { return clamp(RadToDeg(SlipAngle) / 30.0f, 0.f, 1.f); }
    float GetWheelLoadForce() const { return ForceIntoSurface; }
    float GetSurfaceFriction() const { return SurfaceFriction; }
    float GetSlipAngle() const { return SlipAngle; } // [rad], 0..pi/2
    float GetDriveTorque() const { return DriveTorque; } // [N*m]
    float GetBrakeTorque() const { return BrakeTorque; } // [N*m]
    float GetRoadSpeed() const { return GroundVelocityVector.x; }
    float GetWheelGroundSpeed() const { return Omega * Re; }
    // Positive when the wheel is faster than the ground speed.
    float GetSlipMagnitude() const { return GetWheelGroundSpeed() - GetRoadSpeed(); }
    float GetSkidMagnitude() const { return GroundVelocityVector.y; }

    // Lateral and longitudinal forces from the available grip; drive torque
    // spins the wheel up, brake torque slows it.
    void Simulate(float DeltaTime);

    bool BrakeEnabled = true;
    bool HandbrakeEnabled = true;
    bool SteeringEnabled = true;
    bool EngineEnabled = false;
    bool TractionControlEnabled = false;
    bool ABSEnabled = false;
    float FrictionMultiplier = 2.0f;
    float LateralSlipGraphMultiplier = 1.0f;
    float CorneringStiffness = 1000.0f;
    float MaxSteeringAngle = 0.f;
    float MaxBrakeTorque = 0.f;
    float HandbrakeTorque = 0.f;
    WheelConfig::EExternalTorqueCombineMethod ExternalTorqueCombineMethod = WheelConfig::None;

    float Re = 30.f;    // [cm] effective radius
    float Omega = 0.f;  // [rad/s]
    float Sx = 0.f;
    float Inertia = 1.f;
    float DriveTorque = 0.f;      // [N*m]
    float BrakeTorque = 0.f;      // [N*m]
    float ForceIntoSurface = 0.f;
    SimVec3 GroundVelocityVector = {0.f, 0.f, 0.f}; // [cm/s]
    float AngularPosition = 0.f;  // [rad]
    float SteeringAngle = 0.f;    // [degrees]
    float SurfaceFriction = 1.f;
    float MaxOmega = 0.f;

    float ExternalDriveTorque = 0.f; // [N*m]
    float ExternalBrakeTorque = 0.f; // [N*m]

    SimVec3 ForceFromFriction = {0.f, 0.f, 0.f};
    float MassPerWheel = 250.f;

    float SlipVelocity = 0.f;
    float SlipAngle = 0.f;    // angle between the wheel forward axis and the velocity [rad]
    bool bInContact = false;
    uint32_t WheelIndex = 0;
    bool bEngineBraking = false;

    float AppliedLinearDriveForce = 0.f;
    float AppliedLinearBrakeForce = 0.f;
    float LongitudinalAdhesiveLimit = 0.f;
    float LateralAdhesiveLimit = 0.f;
    float SideSlipModifier = 1.f;
    float Spin = 0.f;
    float AvailableGrip = 0.f;
    SimVec3 InputForces = {0.f, 0.f, 0.f};
    bool bClipping = false;
    bool bABSActivated = false;
};

struct AxleConfig {
    FixedArray<uint16_t, AGES_VEHICLE_MAX_WHEELS> WheelIndex; // wheels on this axle
    float RollbarScaling = 0.f;
};

// AGES: the source's axle sim points at its own member setup; here the setup is
// simply a member.
class AxleSim {
public:
    void Simulate(float) {}
    AxleConfig Setup;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_WHEEL_HPP
