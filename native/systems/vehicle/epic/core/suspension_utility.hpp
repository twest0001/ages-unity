// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/SuspensionUtility.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Sprung mass distribution and spring frequency/damping.
#ifndef AGES_VEHICLE_CORE_SUSPENSION_UTILITY_HPP
#define AGES_VEHICLE_CORE_SUSPENSION_UTILITY_HPP

#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {

struct SuspensionUtility {
    // Distribute a body's mass among springs whose positions are given relative
    // to the centre of mass, gravity along local -Z. Returns false if there is
    // no valid distribution (a negative mass or a degenerate layout);
    // OutSprungMasses then holds what was computed. Count is
    // 1..AGES_VEHICLE_MAX_WHEELS and OutSprungMasses has Count elements.
    static bool ComputeSprungMasses(const SimVec3* MassSpringPositions, int32_t Count, float TotalMass,
                                    float* OutSprungMasses);

    // The same, with spring positions in a space whose centre of mass is at
    // LocalCenterOfMass.
    static bool ComputeSprungMasses(const SimVec3* LocalSpringPositions, int32_t Count,
                                    const SimVec3& LocalCenterOfMass, float TotalMass, float* OutSprungMasses);

    // radians/sec; divide by 2 pi for Hz
    static float ComputeNaturalFrequency(float SpringRate, float SprungMass)
    {
        return sqrt(SpringRate / SprungMass);
    }
    static float ComputeCriticalDamping(float SpringRate, float SprungMass)
    {
        const float NaturalFrequency = sqrt(SpringRate / SprungMass);
        return 2.f * SprungMass * NaturalFrequency;
    }
    // A damping ratio of 0.2-0.5 is typical of vehicle suspension.
    static float ComputeDamping(float SpringRate, float SprungMass, float DampingRatio)
    {
        DampingRatio = clamp(DampingRatio, 0.f, 1.f);
        const float NaturalFrequency = sqrt(SpringRate / SprungMass);
        return DampingRatio * 2.f * SprungMass * NaturalFrequency;
    }
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_SUSPENSION_UTILITY_HPP
