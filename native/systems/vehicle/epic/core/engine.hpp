// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/EngineSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Normally aspirated engine driven by one torque curve over the rev range.
#ifndef AGES_VEHICLE_CORE_ENGINE_HPP
#define AGES_VEHICLE_CORE_ENGINE_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

struct EngineConfig {
    NormalisedGraph TorqueCurve; // normalised y over 0..MaxRPM
    float MaxTorque = 0.f;       // [N*m] peak torque of the normalised graph
    uint16_t MaxRPM = 6000;      // last x value of the graph
    uint16_t EngineIdleRPM = 1200;
    float EngineBrakeEffect = 0.2f; // how much the engine slows the vehicle off throttle
    float EngineRevUpMOI = 1.0f;    // how fast the RPM rises out of gear
    float EngineRevDownRate = 1.0f; // how fast it falls out of gear
};

class EngineSim : public VehicleSystem<EngineConfig> {
public:
    EngineSim() = default;
    explicit EngineSim(const EngineConfig* StaticDataIn);

    void StartEngine() { EngineStarted = true; }
    void StopEngine() { EngineStarted = false; }

    void SetThrottle(float InThrottle)
    {
        VehicleUtility::ClampNormalRange(InThrottle);
        ThrottlePosition = InThrottle;
    }

    // With no clutch, a loaded engine follows the wheels: in gear
    // (FreeRunningIn false) the target speed is set from InEngineRPM.
    void SetEngineRPM(bool FreeRunningIn, float InEngineRPM)
    {
        FreeRunning = FreeRunningIn;
        if (!FreeRunning) {
            TargetSpeed = RPMToOmega(clamp(abs(InEngineRPM), static_cast<float>(Setup().EngineIdleRPM),
                                           static_cast<float>(Setup().MaxRPM)));
        }
    }

    void SetMaxTorque(float InTorque) { MaxTorque = InTorque; }

    float GetEngineTorque()
    {
        if (EngineStarted) {
            return ThrottlePosition * GetTorqueFromRPM();
        }
        return 0.f;
    }

    float GetEngineRevRate() const { return RevRate; }

    // AGES: kept as in 5.9: this overload ignores LimitToIdle.
    float GetTorqueFromRPM(bool LimitToIdle = true)
    {
        (void)LimitToIdle;
        return GetTorqueFromRPM(CurrentRPM);
    }
    // Torque from the curve at RPM.
    float GetTorqueFromRPM(float RPM, bool LimitToIdle = true);

    float GetEngineRPM() const { return EngineStarted ? CurrentRPM : 0.f; }
    float GetEngineOmega() const { return Omega; }
    void SetEngineOmega(float EngineOmega) { Omega = EngineOmega; }
    // AGES: restore a saved engine speed. After Simulate the current RPM is
    // always OmegaToRPM(Omega), so a state load sets both; SetEngineOmega alone
    // would leave the next step's torque lookup at the old RPM.
    void RestoreEngineOmega(float EngineOmega)
    {
        Omega = EngineOmega;
        CurrentRPM = OmegaToRPM(Omega);
    }

    void Simulate(float DeltaTime);

protected:
    float MaxTorque = 0.f;        // [N*m]
    float ThrottlePosition = 0.f; // 0..1
    float TargetSpeed = 0.f;      // [rad/s]
    float CurrentRPM = 0.f;
    float DriveTorque = 0.f;      // [N*m]

    float EngineIdleSpeed = 0.f;  // [rad/s]
    float MaxEngineSpeed = 0.f;   // [rad/s]
    bool EngineStarted = true;
    bool FreeRunning = false;     // neutral: no load from wheels or transmission

    float Omega = 0.f;            // [rad/s]
    float RevRate = 0.f;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_ENGINE_HPP
