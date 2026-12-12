// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/SuspensionSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Force suspension: spring, damper, trace placement and wheel offset smoothing.
#ifndef AGES_VEHICLE_CORE_SUSPENSION_HPP
#define AGES_VEHICLE_CORE_SUSPENSION_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

constexpr int32_t kNumSusAveraging = 10; // NUM_SUS_AVERAGING
static_assert(kNumSusAveraging == AGES_VEHICLE_SIM_SMOOTHING, "smoothing ring");

struct SuspensionConfig {
    SuspensionConfig()
    {
        MaxLength = abs(SuspensionMaxRaise) + abs(SuspensionMaxDrop);
        SuspensionSmoothing = clamp(SuspensionSmoothing, 0, kNumSusAveraging);
    }

    void SetSuspensionMaxRaise(float InSuspensionMaxRaise)
    {
        SuspensionMaxRaise = InSuspensionMaxRaise;
        MaxLength = abs(SuspensionMaxRaise) + abs(SuspensionMaxDrop);
    }
    void SetSuspensionMaxDrop(float InSuspensionMaxDrop)
    {
        SuspensionMaxDrop = InSuspensionMaxDrop;
        MaxLength = abs(SuspensionMaxRaise) + abs(SuspensionMaxDrop);
    }

    SimVec3 SuspensionAxis = {0.f, 0.f, -1.f};      // local direction of the traces
    SimVec3 SuspensionForceOffset = {0.f, 0.f, 0.f};// where the force applies, from the wheel
    float SuspensionMaxRaise = 0.f; // [cm]
    float SuspensionMaxDrop = 0.f;  // [cm]
    float MaxLength = 0.f;          // [cm]

    float SpringRate = 1.f;
    float SpringPreload = 0.5f;
    float CompressionDamping = 0.9f;
    float ReboundDamping = 0.9f;
    float RestingForce = 0.f; // spring force on level ground with no body roll

    float Swaybar = 0.5f; // anti-roll bar

    float DampingRatio = 0.3f;  // 0 none, 1 critical
    float WheelLoadRatio = 1.f; // 0 no weight transfer, 1 normal; lower cures lift-off oversteer
    float RaycastSafetyMargin = 0.0f; // raise the start of the trace [cm]

    int32_t SuspensionSmoothing = 6; // 0 off .. 10; smooths the visual wheel movement
};

// World ray/shape trace of one suspension.
struct SuspensionTrace {
    SimVec3 Start = {0.f, 0.f, 0.f};
    SimVec3 End = {0.f, 0.f, 0.f};

    SimVec3 TraceDir() const { return get_safe_normal(End - Start); }
    float Length() const { return size(End - Start); }
};

class SuspensionSim : public VehicleSystem<SuspensionConfig> {
public:
    SuspensionSim() = default;
    explicit SuspensionSim(const SuspensionConfig* SetupIn) : VehicleSystem<SuspensionConfig>(SetupIn) {}

    /* inputs */
    // Suspension length from the trace distance and the wheel radius.
    void SetSuspensionLength(float InLength, float WheelRadius)
    {
        DisplacementInput = InLength - Setup().RaycastSafetyMargin - WheelRadius;
        DisplacementInput = max(0.f, DisplacementInput);
        SpringDisplacement = Setup().MaxLength - DisplacementInput;
    }

    float GetNormalizedLength() const
    {
        float NormalizedLength = 1.0f;
        if (Setup().MaxLength > kSmallNumber) {
            NormalizedLength = DisplacementInput / Setup().MaxLength;
        }
        return max(min(NormalizedLength, 1.0f), 0.0f);
    }

    void SetLocalVelocity(const SimVec3& InVelocity) { LocalVelocity = InVelocity; }
    void SetLocalVelocityFromWorld(const SimPose& InWorldTransform, const SimVec3& InWorldVelocity)
    {
        LocalVelocity = pose_inverse_transform_vector(InWorldTransform, InWorldVelocity);
    }
    void SetLocalRestingPosition(const SimVec3& InOffset) { LocalOffset = InOffset; }
    void SetSpringIndex(uint32_t InIndex) { SpringIndex = InIndex; }

    void UpdateWorldRaycastLocation(const SimPose& BodyTransform, float WheelRadius, SuspensionTrace& OutTrace) const
    {
        const SimVec3 LocalDirection = Setup().SuspensionAxis;
        const SimVec3 WorldLocation = pose_transform_position(BodyTransform, GetLocalRestingPosition());
        const SimVec3 WorldDirection = pose_transform_vector(BodyTransform, LocalDirection);

        OutTrace.Start = WorldLocation - WorldDirection * (Setup().SuspensionMaxRaise + Setup().RaycastSafetyMargin);
        OutTrace.End = WorldLocation + WorldDirection * (Setup().SuspensionMaxDrop + WheelRadius);
    }

    float GetTraceLength(float WheelRadius) const
    {
        return Setup().SuspensionMaxRaise + Setup().RaycastSafetyMargin + Setup().SuspensionMaxDrop + WheelRadius;
    }

    /* outputs */
    // Compression below the fully dropped position (<= 0). With smoothing on,
    // each call pushes the current value into the averaging ring, so call it
    // once per step.
    float GetSpringLength();
    float GetSuspensionForce() const { return SuspensionForce; }
    SimVec3 GetSuspensionForceVector(const SimPose& InTransform) const
    {
        return pose_transform_vector(InTransform, vec3(0.f, 0.f, 1.f)) * SuspensionForce;
    }
    // Calls GetSpringLength (see above).
    float GetSuspensionOffset() { return Setup().SuspensionMaxRaise + GetSpringLength(); }
    const SimVec3& GetLocalRestingPosition() const { return LocalOffset; }

    void Simulate(float DeltaTime);

    /* state, for save and load */
    int32_t GetAveragingCount() const { return AveragingCount; }
    int32_t GetAveragingNum() const { return AveragingNum; }
    float GetLastSpringLength() const { return LastSpringLength; }
    float GetLastDisplacement() const { return LastDisplacement; }
    float GetAveragingLength(int32_t LengthIndex) const { return AveragingLength[LengthIndex]; }

    void SetAveragingCount(int32_t InAveragingCount) { AveragingCount = InAveragingCount; }
    void SetAveragingNum(int32_t InAveragingNum) { AveragingNum = InAveragingNum; }
    void SetLastSpringLength(float InLastSpringLength) { LastSpringLength = InLastSpringLength; }
    void SetLastDisplacement(float InLastDisplacement) { LastDisplacement = InLastDisplacement; }
    void SetAveragingLength(int32_t LengthIndex, float InAveragingLength) { AveragingLength[LengthIndex] = InAveragingLength; }

protected:
    float DisplacementInput = 0.f;
    float LastDisplacement = 0.f;
    SimVec3 LocalVelocity = {0.f, 0.f, 0.f};
    float SuspensionForce = 0.f;

    SimVec3 LocalOffset = {0.f, 0.f, 0.f};
    float SpringDisplacement = 0.f;
    uint32_t SpringIndex = 0;

    float LastSpringLength = 0.f;
    float AveragingLength[kNumSusAveraging] = {};
    int32_t AveragingCount = 0;
    int32_t AveragingNum = 0;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_SUSPENSION_HPP
