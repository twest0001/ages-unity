// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleManagerAsyncCallback.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_VEHICLE_SIM_VEHICLE_INPUT_HPP
#define AGES_VEHICLE_SIM_VEHICLE_INPUT_HPP

#include <cstdint>

#include "src/vehicle_sim.hpp"

namespace ages {
namespace vehicle {

// Order of SimDynamic::smoothed.
enum {
    INPUT_STEERING,
    INPUT_THROTTLE,
    INPUT_BRAKE,
    INPUT_HANDBRAKE,
    INPUT_PITCH,
    INPUT_ROLL,
    INPUT_YAW,
    INPUT_COUNT
};

// The controls the mechanical sim, aerofoils and thrusters read (FControlInputs).
struct ControlInputs {
    float SteeringInput;
    float ThrottleInput;
    float BrakeInput;
    float HandbrakeInput;
    float RollInput;
    float PitchInput;
    float YawInput;
    bool GearUpInput;
    bool GearDownInput;
    int32_t TransmissionType; // AGES_VEHICLE_TRANSMISSION_*
    bool ParkingEnabled;
};

// FVehicleInputRateConfig.
struct InputRate {
    float RiseRate = 5.0f;
    float FallRate = 5.0f;
    int32_t InputCurveFunction = AGES_VEHICLE_RESPONSE_LINEAR;
    uint32_t UserCurveCount = 0;
    ages_vehicle_curve_point UserCurve[AGES_VEHICLE_MAX_CURVE_POINTS] = {};

    float InterpInputValue(float DeltaTime, float CurrentValue, float NewValue) const;
    float CalcControlFunction(float InputValue) const;
};

// The input settings of the movement component.
struct InputConfig {
    InputRate Rate[INPUT_COUNT];
    float IdleBrakeInput = 0.0f;
    float StopThreshold = 10.0f;            // cm/s
    float WrongDirectionThreshold = 100.0f; // cm/s
    bool bReverseAsBrake = true;
    bool bThrottleAsBrake = false;
    bool bParkEnabled = false;
    bool bAutoReverse = true;               // the transmission's flag
};

// CalcThrottleBrakeInput: raw pedals to throttle and brake values.
void CalcThrottleBrakeInput(const InputConfig& Config, float RawThrottleInput, float RawBrakeInput,
                            float ForwardSpeed, int32_t TargetGear, float& ThrottleOut, float& BrakeOut);

// The gear selection at the start of UpdateState. Returns true when the
// transmission should shift (immediately) to *OutGear.
bool SelectGear(const InputConfig& Config, float RawThrottleInput, float RawBrakeInput,
                float ForwardSpeed, int32_t CurrentGear, int32_t TargetGear,
                bool bAutomatic, int32_t* OutGear);

// The sleep state of ProcessSleeping.
struct SleepState {
    bool bSleeping = false;
    int32_t SleepCounter = 0;
    float PrevSteeringInput = 0.0f;
};

// What ProcessSleeping reads each step.
struct SleepInputs {
    const ControlInputs* Inputs;  // smoothed values, before the response curves
    bool bHostBodyAsleep;
    bool bAllWheelsOnGround;      // from the last step
    float UpAxisZ;
    float SpeedSqr;               // (cm/s)^2
    float SleepThreshold;         // cm/s
    float SleepSlopeLimit;        // cosine
    bool bSleepDisabled;
};

void ProcessSleeping(SleepState& State, const SleepInputs& In);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_SIM_VEHICLE_INPUT_HPP
