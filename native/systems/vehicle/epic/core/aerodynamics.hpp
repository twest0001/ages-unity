// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/AerodynamicsSystem.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Body drag and down-force (or lift) against speed.
#ifndef AGES_VEHICLE_CORE_AERODYNAMICS_HPP
#define AGES_VEHICLE_CORE_AERODYNAMICS_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

struct AerodynamicsConfig {
    float AreaMetresSquared = 2.0f;
    float DragCoefficient = 0.1f;      // always positive
    float DownforceCoefficient = 0.1f; // positive down-force, negative lift
};

class AerodynamicsSim : public VehicleSystem<AerodynamicsConfig> {
public:
    AerodynamicsSim() = default;
    explicit AerodynamicsSim(const AerodynamicsConfig* SetupIn);

    // Air, water, ...
    void SetDensityOfMedium(float DensityIn) { DensityOfMedium = DensityIn; }
    void SetDragCoefficient(float InCoeffient)
    {
        DragCoefficient = InCoeffient;
        EffectiveDragConstant = 0.5f * Setup().AreaMetresSquared * DragCoefficient;
    }
    void SetDownforceCoefficient(float InCoeffient)
    {
        DownforceCoefficient = InCoeffient;
        EffectiveLiftConstant = 0.5f * Setup().AreaMetresSquared * DownforceCoefficient;
    }

    // Velocities in m/s, forces in N.
    float GetDragForceFromVelocity(float VelocityIn) const
    {
        return -EffectiveDragConstant * DensityOfMedium * VelocityIn * VelocityIn;
    }
    float GetLiftForceFromVelocity(float VelocityIn) const
    {
        return -EffectiveLiftConstant * DensityOfMedium * VelocityIn * VelocityIn;
    }
    // Drag on X (against the velocity), down-force on Z.
    SimVec3 GetCombinedForces(float VelocityIn) const;

protected:
    float DownforceCoefficient = 0.f;
    float DragCoefficient = 0.f;
    float DensityOfMedium = 1.225f;
    float EffectiveDragConstant = 0.f;
    float EffectiveLiftConstant = 0.f;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_AERODYNAMICS_HPP
