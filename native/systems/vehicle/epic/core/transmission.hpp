// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/TransmissionSystem.h
//           Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/TransmissionUtility.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Gearbox with automatic shifting, differential type and per-wheel torque split.
#ifndef AGES_VEHICLE_CORE_TRANSMISSION_HPP
#define AGES_VEHICLE_CORE_TRANSMISSION_HPP

#include "epic/core/wheel.hpp"

namespace ages {
namespace vehicle {

enum class ETransmissionType : int32_t { Manual = 0, Automatic = 1 };
static_assert(static_cast<int32_t>(ETransmissionType::Manual) == AGES_VEHICLE_TRANSMISSION_MANUAL, "type");
static_assert(static_cast<int32_t>(ETransmissionType::Automatic) == AGES_VEHICLE_TRANSMISSION_AUTOMATIC, "type");

enum class EDifferentialType : int32_t {
    UndefinedDrive = 0,
    AllWheelDrive,
    FrontWheelDrive,
    RearWheelDrive,
};
static_assert(static_cast<int32_t>(EDifferentialType::UndefinedDrive) == AGES_VEHICLE_DIFF_UNDEFINED, "diff");
static_assert(static_cast<int32_t>(EDifferentialType::AllWheelDrive) == AGES_VEHICLE_DIFF_AWD, "diff");
static_assert(static_cast<int32_t>(EDifferentialType::FrontWheelDrive) == AGES_VEHICLE_DIFF_FWD, "diff");
static_assert(static_cast<int32_t>(EDifferentialType::RearWheelDrive) == AGES_VEHICLE_DIFF_RWD, "diff");

struct DifferentialConfig {
    EDifferentialType DifferentialType = EDifferentialType::RearWheelDrive;
    float FrontRearSplit = 0.5f; // AWD: 0 all front, 1 all rear
};

class DifferentialSim : public VehicleSystem<DifferentialConfig> {
public:
    DifferentialSim() = default;
    explicit DifferentialSim(const DifferentialConfig* SetupIn)
        : VehicleSystem<DifferentialConfig>(SetupIn), FrontRearSplit(SetupIn->FrontRearSplit) {}

    float FrontRearSplit = 0.5f;
};

struct TransmissionConfig {
    FixedArray<float, AGES_VEHICLE_MAX_FORWARD_GEARS> ForwardRatios;
    FixedArray<float, AGES_VEHICLE_MAX_REVERSE_GEARS> ReverseRatios;
    float FinalDriveRatio = 1.f;

    uint32_t ChangeUpRPM = 5000;
    uint32_t ChangeDownRPM = 2500;
    float GearChangeTime = 0.2f; // [s]

    float TransmissionEfficiency = 1.f; // friction losses; about 0.94 is typical
    ETransmissionType TransmissionType = ETransmissionType::Automatic;
    bool AutoReverse = true; // brake after stopping selects reverse
};

class TransmissionSim : public VehicleSystem<TransmissionConfig> {
public:
    TransmissionSim() = default;
    explicit TransmissionSim(const TransmissionConfig* SetupIn) : VehicleSystem<TransmissionConfig>(SetupIn) {}

    // Target a gear (reverse < 0, neutral 0, forward > 0), clamped to the setup;
    // Immediate skips the gear change time.
    void SetGear(int32_t InGear, bool Immediate = false);
    void ChangeUp() { SetGear(TargetGear + 1); }
    void ChangeDown() { SetGear(TargetGear - 1); }
    void SetEngineRPM(float InRPM) { EngineRPM = InRPM; }
    void SetAllowedToChangeGear(bool OkToChangeIn) { AllowedToChangeGear = OkToChangeIn; }

    int32_t GetCurrentGear() const { return CurrentGear; }
    int32_t GetTargetGear() const { return TargetGear; }
    float GetCurrentGearChangeTime() const { return CurrentGearChangeTime; }
    void SetCurrentGear(int32_t InCurrentGear) { CurrentGear = InCurrentGear; }
    void SetTargetGear(int32_t InTargetGear) { TargetGear = InTargetGear; }
    void SetCurrentGearChangeTime(float InCurrentGearChangeTime) { CurrentGearChangeTime = InCurrentGearChangeTime; }
    bool IsCurrentlyChangingGear() const { return CurrentGear != TargetGear; }
    bool IsOutOfGear() const { return (CurrentGear == 0) || IsCurrentlyChangingGear(); }

    // Combined ratio with the final drive; negative in reverse, 0 in neutral.
    float GetGearRatio(int32_t InGear);

    float GetTransmissionRPM(float InEngineRPM, int32_t InGear)
    {
        if (InGear == 0) { // neutral: no divide by zero
            return 0.0f;
        }
        return InEngineRPM / GetGearRatio(InGear);
    }
    float GetTransmissionRPM() { return GetTransmissionRPM(EngineRPM, CurrentGear); }
    float GetTransmissionTorque(float InEngineTorque)
    {
        return InEngineTorque * GetGearRatio(GetCurrentGear()) * Setup().TransmissionEfficiency;
    }
    // Engine RPM implied by the wheel RPM in the current gear (no clutch slip).
    float GetEngineRPMFromWheelRPM(float InWheelRPM) { return InWheelRPM * GetGearRatio(GetCurrentGear()); }

    // Automatic shifting and the gear change time (the box is in neutral meanwhile).
    void Simulate(float DeltaTime);

    void CorrectGearInputRange(int32_t& GearIndexInOut) const
    {
        GearIndexInOut = clamp(GearIndexInOut, -Setup().ReverseRatios.Num(), Setup().ForwardRatios.Num());
    }

private:
    int32_t CurrentGear = 0;
    int32_t TargetGear = 0;
    float CurrentGearChangeTime = 0.f;
    float EngineRPM = 0.f;
    bool AllowedToChangeGear = true;
};

// Which wheels the differential drives, and each one's share of the torque.
class TransmissionUtility {
public:
    static bool IsWheelPowered(EDifferentialType DifferentialType, const WheelSim& PWheel)
    {
        return IsWheelPowered(DifferentialType, PWheel.Setup().AxleType, PWheel.EngineEnabled);
    }
    static bool IsWheelPowered(EDifferentialType DifferentialType, WheelConfig::EAxleType AxleType,
                               bool EngineEnabled = false);
    static int32_t GetNumWheelsOnAxle(WheelConfig::EAxleType AxleType, const WheelSim* Wheels, int32_t WheelCount);
    static int32_t GetNumDrivenWheels(const WheelSim* Wheels, int32_t WheelCount);
    static float GetTorqueRatioForWheel(const DifferentialSim& PDifferential, int32_t WheelIndex,
                                        const WheelSim* Wheels, int32_t WheelCount);
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_TRANSMISSION_HPP
