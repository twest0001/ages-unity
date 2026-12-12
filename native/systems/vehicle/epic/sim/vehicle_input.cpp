// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleManagerAsyncCallback.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/sim/vehicle_input.hpp"

namespace ages {
namespace vehicle {
namespace {

constexpr float kSmallNumber = 1.e-8f;      // SMALL_NUMBER
constexpr float kKindaSmallNumber = 1.e-4f; // KINDA_SMALL_NUMBER
// FVehicleDebugParams defaults.
constexpr float kControlInputWakeTolerance = 0.02f;
constexpr int32_t kSleepCounterThreshold = 15;

inline float Clamp(float V, float Lo, float Hi) { return V < Lo ? Lo : (V > Hi ? Hi : V); }
inline float Abs(float V) { return V < 0.0f ? -V : V; }

// A rich curve with linear segments, clamped at both ends.
float EvalCurve(const ages_vehicle_curve_point* Points, uint32_t Count, float X)
{
    if (X <= Points[0].x) return Points[0].y;
    for (uint32_t i = 1; i < Count; ++i)
    {
        if (X <= Points[i].x)
        {
            const float Span = Points[i].x - Points[i - 1].x;
            const float T = Span > 0.0f ? (X - Points[i - 1].x) / Span : 1.0f;
            return Points[i - 1].y + (Points[i].y - Points[i - 1].y) * T;
        }
    }
    return Points[Count - 1].y;
}

} // namespace

float InputRate::InterpInputValue(float DeltaTime, float CurrentValue, float NewValue) const
{
    const float DeltaValue = NewValue - CurrentValue;

    // We are "rising" when DeltaValue has the same sign as CurrentValue (i.e. delta causes
    // an absolute magnitude gain) OR we were at 0 before, and our delta is no longer 0.
    const bool bRising = ((DeltaValue > 0.0f) == (CurrentValue > 0.0f)) ||
        ((DeltaValue != 0.f) && (CurrentValue == 0.f));

    const float MaxDeltaValue = DeltaTime * (bRising ? RiseRate : FallRate);
    const float ClampedDeltaValue = Clamp(DeltaValue, -MaxDeltaValue, MaxDeltaValue);
    return CurrentValue + ClampedDeltaValue;
}

float InputRate::CalcControlFunction(float InputValue) const
{
    // user defined curve
    switch (InputCurveFunction)
    {
    case AGES_VEHICLE_RESPONSE_CUSTOM:
    {
        if (UserCurveCount > 0)
        {
            const float Output = Clamp(EvalCurve(UserCurve, UserCurveCount, Abs(InputValue)), 0.0f, 1.0f);
            return (InputValue < 0.f) ? -Output : Output;
        }
        return InputValue;
    }
    case AGES_VEHICLE_RESPONSE_SQUARED:
        return (InputValue < 0.f) ? -InputValue * InputValue : InputValue * InputValue;
    case AGES_VEHICLE_RESPONSE_LINEAR:
    default:
        return InputValue;
    }
}

void CalcThrottleBrakeInput(const InputConfig& Config, float RawThrottleInput, float RawBrakeInput,
                            float ForwardSpeed, int32_t TargetGear, float& ThrottleOut, float& BrakeOut)
{
    BrakeOut = RawBrakeInput;
    ThrottleOut = RawThrottleInput;

    if (Config.bReverseAsBrake)
    {
        if (RawThrottleInput > 0.f)
        {
            // car moving backwards but player wants to move forwards...
            // if vehicle is moving backwards, then press brake
            if (Config.bThrottleAsBrake && ForwardSpeed < -Config.WrongDirectionThreshold)
            {
                BrakeOut = 1.0f;
                ThrottleOut = 0.0f;
            }
        }
        else if (RawBrakeInput > 0.f)
        {
            // car moving forwards but player wants to move backwards...
            // if vehicle is moving forwards, then press brake
            if (ForwardSpeed > Config.WrongDirectionThreshold)
            {
                BrakeOut = 1.0f;
                ThrottleOut = 0.0f;
            }
            else if (TargetGear < 0)
            {
                ThrottleOut = RawBrakeInput;
                BrakeOut = 0.0f;
            }
        }
        else
        {
            // if player isn't pressing forward or backwards...
            if (ForwardSpeed < Config.StopThreshold && ForwardSpeed > -Config.StopThreshold) //auto brake
            {
                // AGES: kept as in 5.9: no brake here (the source comments it out).
            }
            else
            {
                BrakeOut = Config.IdleBrakeInput;
            }
        }

        ThrottleOut = Clamp(ThrottleOut, 0.0f, 1.0f);
        BrakeOut = Clamp(BrakeOut, 0.0f, 1.0f);
    }
    else
    {
        BrakeOut = Abs(RawBrakeInput);

        // if player isn't pressing forward or backwards...
        if (RawBrakeInput < kSmallNumber && RawThrottleInput < kSmallNumber)
        {
            if (ForwardSpeed < Config.StopThreshold && ForwardSpeed > -Config.StopThreshold) //auto brake
            {
                BrakeOut = 1.f;
            }
        }
    }
}

// AGES: the source keeps a separate game-side TargetGear and writes it to the
// transmission; here it is the transmission's target gear. They differ in the
// source only after a manual up or down shift crosses neutral.
bool SelectGear(const InputConfig& Config, float RawThrottleInput, float RawBrakeInput,
                float ForwardSpeed, int32_t CurrentGear, int32_t TargetGear,
                bool bAutomatic, int32_t* OutGear)
{
    if (Config.bReverseAsBrake)
    {
        // Automatically shift between reverse and first gear based on input.
        // Throttle takes priority when both inputs are pressed to avoid gear oscillation.
        if (RawThrottleInput > kKindaSmallNumber && TargetGear <= 0)
        {
            *OutGear = 1;
            return true;
        }
        // AGES: the ABI's AUTO_REVERSE transmission flag also gates this (the 5.9
        // classic sim stores bUseAutoReverse but does not read it).
        if (Config.bAutoReverse && RawBrakeInput > kKindaSmallNumber &&
            RawThrottleInput <= kKindaSmallNumber && TargetGear >= 0)
        {
            if (Abs(ForwardSpeed) < Config.WrongDirectionThreshold)
            {
                *OutGear = -1;
                return true;
            }
        }
    }
    else if (bAutomatic)
    {
        if (RawThrottleInput > kKindaSmallNumber && CurrentGear == 0 && TargetGear == 0)
        {
            *OutGear = 1;
            return true;
        }
    }
    return false;
}

void ProcessSleeping(SleepState& State, const SleepInputs& In)
{
    const bool PrevSleeping = State.bSleeping;
    // AGES: the source copies the body's sleep state. Here a vehicle that asked
    // to sleep also stays asleep while its body is still, so a host that does
    // not put the body to sleep does not flip it awake every step.
    State.bSleeping = In.bHostBodyAsleep ||
        (PrevSleeping && In.SpeedSqr < In.SleepThreshold * In.SleepThreshold);

    // The physics system has woken vehicle up due to a collision or something
    if (PrevSleeping && !State.bSleeping)
    {
        State.SleepCounter = 0;
    }

    const ControlInputs& C = *In.Inputs;
    const bool bControlInputPressed = (C.ThrottleInput >= kControlInputWakeTolerance)
        || (C.BrakeInput >= kControlInputWakeTolerance)
        || (Abs(C.SteeringInput - State.PrevSteeringInput) >= kControlInputWakeTolerance)
        || (C.RollInput >= kControlInputWakeTolerance)
        || (C.PitchInput >= kControlInputWakeTolerance)
        || (C.YawInput >= kControlInputWakeTolerance);

    State.PrevSteeringInput = C.SteeringInput;

    // Wake if control input pressed
    if (bControlInputPressed || In.bSleepDisabled)
    {
        State.bSleeping = false;
        State.SleepCounter = 0;
    }
    else if (!State.bSleeping && In.bAllWheelsOnGround && (In.UpAxisZ > In.SleepSlopeLimit))
    {
        if (In.SpeedSqr < (In.SleepThreshold * In.SleepThreshold))
        {
            if (State.SleepCounter < kSleepCounterThreshold)
            {
                State.SleepCounter++;
            }
            else
            {
                State.bSleeping = true;
            }
        }
    }
}

} // namespace vehicle
} // namespace ages
