// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/SteeringSystem.h
//           Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/SteeringUtility.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Steering: one angle, inside/outside angle ratio, or Ackermann linkage.
#ifndef AGES_VEHICLE_CORE_STEERING_HPP
#define AGES_VEHICLE_CORE_STEERING_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

enum class ESteerType : int32_t {
    SingleAngle = 0,
    AngleRatio,
    Ackermann,
};
static_assert(static_cast<int32_t>(ESteerType::SingleAngle) == AGES_VEHICLE_STEER_SINGLE_ANGLE, "steer");
static_assert(static_cast<int32_t>(ESteerType::AngleRatio) == AGES_VEHICLE_STEER_ANGLE_RATIO, "steer");
static_assert(static_cast<int32_t>(ESteerType::Ackermann) == AGES_VEHICLE_STEER_ACKERMANN, "steer");

struct SteeringConfig {
    ESteerType SteeringType = ESteerType::AngleRatio;
    float AngleRatio = 0.7f;
    float TrackWidth = 1.8f;
    float WheelBase = 3.8f;
    float MaxSteeringAngle = 0.f; // AGES: the source leaves it uninitialised
    Graph SpeedVsSteeringCurve;   // x speed [MPH], y steering scale
};

// Steering linkage geometry:
//  T track width, W wheelbase, H steering rod to axle centre, R rod end
//  length, S half steering rod length.
struct SteeringUtility {
    // Intersection of two circles of radius R1 and R2 whose centres are D apart,
    // on the x axis. False (OutIntersection 0) if they do not intersect.
    static bool IntersectTwoCircles(float R1, float R2, float D, Vec2& OutIntersection)
    {
        OutIntersection.Set(0, 0);
        if ((D > (R1 + R2)) || (D < (R1 - R2))) {
            return false;
        }
        const float TwoD = D * 2.0f;
        const float R1Sqr = R1 * R1;
        const float R2Sqr = R2 * R2;
        const float DSqr = D * D;

        OutIntersection.X = (DSqr - R2Sqr + R1Sqr) / TwoD;
        OutIntersection.Y = sqrt(4.0f * DSqr * R1Sqr - Sqr(DSqr - R2Sqr + R1Sqr)) / TwoD;
        return true;
    }

    static void CalculateAkermannAngle(bool Flip, float Input, const Vec2& C2, float R1, float R2,
                                       float& OutSteerAngle, Vec2& OutC1, Vec2& OutPt)
    {
        if (Flip) {
            Input = -Input;
        }
        OutC1.Set(0.0f + Input, 0.0f);

        const Vec2 C2RelC1 = C2 - OutC1;
        const float Angle = RadToDeg(atan2(C2RelC1.Y, C2RelC1.X));

        // D is not fixed because C1 moves with the steering rack
        const float D = C2RelC1.Size();

        Vec2 Intersection;
        IntersectTwoCircles(R1, R2, D, Intersection);
        Intersection.Y = -Intersection.Y;

        const Vec2 Arm = Intersection.GetRotated(Angle);
        OutPt = OutC1 + Arm;

        const Vec2 WheelArm = C2 - OutPt;
        OutSteerAngle = RadToDeg(atan2(WheelArm.X, WheelArm.Y));
    }

    static float CalculateBetaDegrees(float TrackWidth, float WheelBase)
    {
        return RadToDeg(atan2(TrackWidth * 0.5f, WheelBase));
    }
    static void AkermannSetup(float T, float Beta, float R, float& OutH, float& OutS)
    {
        OutH = R * cos(DegToRad(Beta));
        OutS = T - 2.0f * R * sin(DegToRad(Beta));
    }
    static void CalcJointPositions(float T, float Beta, float R, Vec2& C1, float& R1, Vec2& C2, float& R2)
    {
        const float H = R * cos(DegToRad(Beta));
        const float S = T - 2.0f * R * sin(DegToRad(Beta));

        C1.Set(0.f, 0.f);
        C2.Set(T * 0.5f, H);
        R1 = S * 0.5f;
        R2 = R;
    }
};

class AckermannSim : public VehicleSystem<SteeringConfig> {
public:
    AckermannSim() = default;
    // Reads TrackWidth and WheelBase from the setup now.
    explicit AckermannSim(const SteeringConfig* SetupIn);

    void GetLeftHingeLocations(Vec2& OutC1, Vec2& OutP, Vec2& OutC2) const;
    void GetRightHingeLocations(Vec2& OutC1, Vec2& OutP, Vec2& OutC2) const;
    // Wheel angles [degrees] for a normalised input.
    void CalculateAkermannAngle(float Input, float& OutSteerLeft, float& OutSteerRight);
    float GetMaxAckermanAngle() const { return MaxAckermanAngle; }

private:
    Vec2 C1;
    Vec2 C2;
    float R1 = 0.f;
    float R2 = 0.f;
    float SteerInputScaling = 10.0f;
    float MaxAckermanAngle = 0.f;

    Vec2 LeftRodPt, RightRodPt;
    Vec2 LeftPivot;
    Vec2 RightPivot;

    float RestAngle = 0.f;
};

class SteeringSim : public VehicleSystem<SteeringConfig> {
public:
    SteeringSim() = default;
    explicit SteeringSim(const SteeringConfig* SetupIn)
        : VehicleSystem<SteeringConfig>(SetupIn), Ackermann(SetupIn) {}

    float GetSteeringFromVelocity(float VelocityMPH) const { return Setup().SpeedVsSteeringCurve.EvaluateY(VelocityMPH); }

    // Wheel angle [degrees]; WheelSide is -1 left, +1 right.
    float GetSteeringAngle(float InNormSteering, float MaxSteeringAngle, float WheelSide)
    {
        float OutSteeringAngle = 0.f;
        switch (Setup().SteeringType) {
        case ESteerType::AngleRatio: {
            const bool OutsideWheel = (InNormSteering * WheelSide) > 0.f;
            OutSteeringAngle = InNormSteering * (OutsideWheel ? MaxSteeringAngle : MaxSteeringAngle * Setup().AngleRatio);
        } break;
        case ESteerType::Ackermann: {
            float SteerLHS;
            float SteerRHS;
            Ackermann.CalculateAkermannAngle(-InNormSteering, SteerLHS, SteerRHS);
            OutSteeringAngle = (WheelSide < 0.0f) ? -SteerLHS : SteerRHS;
            OutSteeringAngle *= (MaxSteeringAngle / Ackermann.GetMaxAckermanAngle());
        } break;
        default:
        case ESteerType::SingleAngle:
            OutSteeringAngle = MaxSteeringAngle * InNormSteering;
            break;
        }
        return OutSteeringAngle;
    }

    AckermannSim Ackermann;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_STEERING_HPP
