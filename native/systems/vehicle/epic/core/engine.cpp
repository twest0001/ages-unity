// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/EngineSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/engine.hpp"

namespace ages {
namespace vehicle {

EngineSim::EngineSim(const EngineConfig* StaticDataIn)
    : VehicleSystem<EngineConfig>(StaticDataIn)
{
    MaxTorque = Setup().MaxTorque;
    EngineIdleSpeed = RPMToOmega(Setup().EngineIdleRPM);
    MaxEngineSpeed = RPMToOmega(Setup().MaxRPM);
}

float EngineSim::GetTorqueFromRPM(float RPM, bool LimitToIdle)
{
    if (!EngineStarted || (abs(RPM - static_cast<float>(Setup().MaxRPM)) < 1.0f) || Setup().MaxRPM == 0) {
        return 0.f;
    }
    if (LimitToIdle) {
        RPM = clamp(RPM, static_cast<float>(Setup().EngineIdleRPM), static_cast<float>(Setup().MaxRPM));
    }
    return Setup().TorqueCurve.GetValue(RPM, Setup().MaxRPM, MaxTorque);
}

void EngineSim::Simulate(float DeltaTime)
{
    if (!EngineStarted) {
        return;
    }

    if (FreeRunning) {
        const float PrevOmega = Omega;
        Omega += GetEngineTorque() * DeltaTime / Setup().EngineRevUpMOI;

        const float Decel = Setup().EngineRevDownRate * Sqr((Omega - 0.5f * EngineIdleSpeed) / MaxEngineSpeed);
        Omega -= Decel * DeltaTime;

        RevRate = (Omega - PrevOmega) / DeltaTime;
    } else {
        const float PrevOmega = Omega;
        Omega += (TargetSpeed - Omega) * 4.0f * DeltaTime;
        RevRate = (Omega - PrevOmega) / DeltaTime;
    }

    // we don't let the engine stall
    if (Omega < EngineIdleSpeed) {
        Omega = EngineIdleSpeed;
    }

    // engine speed == Omega
    CurrentRPM = OmegaToRPM(Omega);
}

} // namespace vehicle
} // namespace ages
