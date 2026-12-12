// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/TransmissionSystem.cpp
//           Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/TransmissionUtility.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/transmission.hpp"

namespace ages {
namespace vehicle {

void TransmissionSim::SetGear(int32_t InGear, bool Immediate)
{
    CorrectGearInputRange(InGear);

    TargetGear = InGear;

    if (TargetGear != CurrentGear) {
        if (Immediate || Setup().GearChangeTime == 0.f) {
            CurrentGear = TargetGear;
        } else {
            CurrentGear = 0; // through neutral for GearChangeTime
            CurrentGearChangeTime = Setup().GearChangeTime;
        }
    }
}

float TransmissionSim::GetGearRatio(int32_t InGear)
{
    CorrectGearInputRange(InGear);

    if (InGear > 0) {
        return Setup().ForwardRatios[InGear - 1] * Setup().FinalDriveRatio;
    } else if (InGear < 0) {
        return -Setup().ReverseRatios[abs(InGear) - 1] * Setup().FinalDriveRatio;
    }
    return 0.f; // neutral has no ratio
}

void TransmissionSim::Simulate(float DeltaTime)
{
    if (Setup().TransmissionType == ETransmissionType::Automatic) {
        // not mid-change, and not while the wheels spin up unloaded
        if (!IsCurrentlyChangingGear() && AllowedToChangeGear) {
            if (EngineRPM >= static_cast<float>(Setup().ChangeUpRPM)) {
                if (CurrentGear > 0) {
                    ChangeUp();
                } else {
                    ChangeDown();
                }
            } else if (EngineRPM <= static_cast<float>(Setup().ChangeDownRPM) && abs(CurrentGear) > 1) {
                // don't change down to neutral
                if (CurrentGear > 0) {
                    ChangeDown();
                } else {
                    ChangeUp();
                }
            }
        }
    }

    if (CurrentGear != TargetGear) {
        CurrentGearChangeTime -= DeltaTime;
        if (CurrentGearChangeTime <= 0.f) {
            CurrentGearChangeTime = 0.f;
            CurrentGear = TargetGear;
        }
    }
}

bool TransmissionUtility::IsWheelPowered(EDifferentialType DifferentialType, WheelConfig::EAxleType AxleType,
                                         bool EngineEnabled)
{
    if ((DifferentialType == EDifferentialType::UndefinedDrive) || (AxleType == WheelConfig::UndefinedAxle)) {
        return EngineEnabled;
    }
    if (DifferentialType == EDifferentialType::AllWheelDrive) {
        return true;
    }
    if (DifferentialType == EDifferentialType::FrontWheelDrive) {
        return AxleType == WheelConfig::Front;
    }
    if (DifferentialType == EDifferentialType::RearWheelDrive) {
        return AxleType == WheelConfig::Rear;
    }
    return EngineEnabled;
}

int32_t TransmissionUtility::GetNumWheelsOnAxle(WheelConfig::EAxleType AxleType, const WheelSim* Wheels,
                                                int32_t WheelCount)
{
    int32_t Count = 0;
    for (int32_t WheelIdx = 0; WheelIdx < WheelCount; WheelIdx++) {
        if (Wheels[WheelIdx].Setup().AxleType == AxleType) {
            Count++;
        }
    }
    return Count;
}

int32_t TransmissionUtility::GetNumDrivenWheels(const WheelSim* Wheels, int32_t WheelCount)
{
    int32_t Count = 0;
    for (int32_t WheelIdx = 0; WheelIdx < WheelCount; WheelIdx++) {
        if (Wheels[WheelIdx].EngineEnabled) {
            Count++;
        }
    }
    return Count;
}

float TransmissionUtility::GetTorqueRatioForWheel(const DifferentialSim& PDifferential, int32_t WheelIndex,
                                                  const WheelSim* Wheels, int32_t WheelCount)
{
    float TorqueRatio = 0;

    const WheelSim& PWheel = Wheels[WheelIndex];
    const EDifferentialType DifferentialType = PDifferential.Setup().DifferentialType;

    // no differential override: split between the powered wheels
    if ((DifferentialType == EDifferentialType::UndefinedDrive)
        || (PWheel.Setup().AxleType == WheelConfig::UndefinedAxle)) {
        if (PWheel.EngineEnabled) {
            TorqueRatio = 1.f / static_cast<float>(GetNumDrivenWheels(Wheels, WheelCount));
        }
    } else if (DifferentialType == EDifferentialType::AllWheelDrive) {
        if (WheelCount > 0) {
            const float SplitTorque = PWheel.Setup().AxleType == WheelConfig::Front
                                          ? (1.0f - PDifferential.FrontRearSplit)
                                          : PDifferential.FrontRearSplit;
            const int32_t NumWheelsOnAxle = GetNumWheelsOnAxle(PWheel.Setup().AxleType, Wheels, WheelCount);
            TorqueRatio = SplitTorque / static_cast<float>(NumWheelsOnAxle);
        }
    } else if (DifferentialType == EDifferentialType::FrontWheelDrive
               && PWheel.Setup().AxleType == WheelConfig::Front) {
        TorqueRatio = 1.0f / static_cast<float>(GetNumWheelsOnAxle(WheelConfig::Front, Wheels, WheelCount));
    } else if (DifferentialType == EDifferentialType::RearWheelDrive
               && PWheel.Setup().AxleType == WheelConfig::Rear) {
        TorqueRatio = 1.0f / static_cast<float>(GetNumWheelsOnAxle(WheelConfig::Rear, Wheels, WheelCount));
    }

    return TorqueRatio;
}

} // namespace vehicle
} // namespace ages
