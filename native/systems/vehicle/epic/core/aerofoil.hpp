// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/AerofoilSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A flat aerofoil surface: lift and drag from its angle of attack.
#ifndef AGES_VEHICLE_CORE_AEROFOIL_HPP
#define AGES_VEHICLE_CORE_AEROFOIL_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

enum class EAerofoilType : int32_t { Fixed = 0, Wing, Rudder, Elevator };
static_assert(static_cast<int32_t>(EAerofoilType::Fixed) == AGES_VEHICLE_AEROFOIL_FIXED, "aerofoil");
static_assert(static_cast<int32_t>(EAerofoilType::Wing) == AGES_VEHICLE_AEROFOIL_WING, "aerofoil");
static_assert(static_cast<int32_t>(EAerofoilType::Rudder) == AGES_VEHICLE_AEROFOIL_RUDDER, "aerofoil");
static_assert(static_cast<int32_t>(EAerofoilType::Elevator) == AGES_VEHICLE_AEROFOIL_ELEVATOR, "aerofoil");

struct AerofoilConfig {
    SimVec3 Offset = {0.f, 0.f, 0.f}; // [cm]
    SimVec3 UpAxis = {0.f, 0.f, 1.f};
    float Area = 5.0f;     // [m^2]
    float Camber = 3.0f;   // [degrees]
    float MaxControlAngle = 1.f;
    float StallAngle = 16.0f;
    float MaxCeiling = 1E30f;
    float MinCeiling = -1E30f;
    EAerofoilType Type = EAerofoilType::Fixed;
    float LiftMultiplier = 1.0f;
    float DragMultiplier = 1.0f;
};

class Aerofoil : public VehicleSystem<AerofoilConfig> {
public:
    Aerofoil() = default;
    explicit Aerofoil(const AerofoilConfig* SetupIn);

    void SetAerofoilId(int32_t Id) { AerofoilId = Id; }
    void SetControlSurface(float CtrlSurfaceInput) { ControlSurfaceAngle = CtrlSurfaceInput * Setup().MaxControlAngle; }
    void SetDensityOfMedium(float InDensity) { CurrentAirDensity = InDensity; }
    SimVec3 GetAxis() const { return Setup().UpAxis; }
    SimVec3 GetOffset() const { return Setup().Offset; }
    float GetAngleOfAttack() const { return AngleOfAttack; } // [degrees], last GetForce

    SimVec3 GetCenterOfLiftOffset() const;

    // Lift plus drag from the velocity v (m/s) of the surface. As in the source
    // the BodyTransform, Altitude and DeltaTime are not used.
    SimVec3 GetForce(const SimPose& BodyTransform, const SimVec3& v, float Altitude, float DeltaTime);

    // 0.5 * density * v^2
    float CalcDynamicPressure(float VelocitySqr, float InAltitude) const;
    // The centre of lift moves with the angle of attack.
    float CalcCentreOfLift() const;
    float CalcDragCoefficient(float InAngleOfAttack, float InControlSurfaceAngle) const;
    // Control surface deflection counts as moving the whole aerofoil.
    float CalcLiftCoefficient(float InAngleOfAttack, float InControlSurfaceAngle) const;
    // Angle between the aerofoil and the airflow [degrees].
    float CalcAngleOfAttackDegrees(const SimVec3& UpAxis, const SimVec3& InAirflowVector) const;

private:
    float CurrentAirDensity = 1.225f;
    float AngleOfAttack = 0.f;
    float ControlSurfaceAngle = 0.f;
    SimVec3 AirflowNormal = {0.f, 0.f, 0.f};
    int32_t AerofoilId = 0;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_AEROFOIL_HPP
