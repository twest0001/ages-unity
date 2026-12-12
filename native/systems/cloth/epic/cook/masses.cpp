// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationSolver.cpp
//   (SetParticleMassUniform, SetParticleMassFromTotalMass, SetParticleMassFromDensity,
//   SetParticleMassPerArea, ParticleMassUpdateDensity, ParticleMassClampAndKinematicStateUpdate),
//   ChaosClothingSimulationCloth.cpp (mass setup)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cooked inverse masses. Density arrives already in kg/cm^2 (5.9 divides kg/m^2 by
// WorldScale^2). Config mass values have no weight map here.

#include "ages/cloth/mesh.hpp"

#include "cook.hpp"

namespace ages {
namespace cloth {

bool cook_inverse_masses(Host host, View<const Vec3> positions, View<const Tri> triangles, const AssetCookInput& in,
                         const uint8_t* kinematic, Real* out_inv_mass)
{
    const int32_t n = positions.count;
    Array<Real> mass(host, AGES_MEM_TEMP);
    Array<uint8_t> used(host, AGES_MEM_TEMP);
    if (!mass.resize(uint32_t(n)) || !used.resize(uint32_t(n))) return false;
    for (int32_t t = 0; t < triangles.count; ++t)
        for (int c = 0; c < 3; ++c) used[uint32_t(triangles[t].v[c])] = 1;

    if (in.mass_mode == AGES_CLOTH_MASS_UNIFORM) {
        for (int32_t i = 0; i < n; ++i) mass[uint32_t(i)] = used[uint32_t(i)] ? in.uniform_mass : Real(0);
    } else {
        // A third of every connected triangle's area...
        Real total_area = 0;
        for (int32_t t = 0; t < triangles.count; ++t) {
            const Tri& tri = triangles[t];
            const Real area = Real(0.5) * Vec3::cross(positions[tri.v[1]] - positions[tri.v[0]],
                                                      positions[tri.v[2]] - positions[tri.v[0]])
                                              .size();
            total_area += area;
            const Real third = area / Real(3);
            for (int c = 0; c < 3; ++c) mass[uint32_t(tri.v[c])] += third;
        }
        // ...times the density.
        const Real density = in.mass_mode == AGES_CLOTH_MASS_TOTAL
                                 ? (total_area > 0 ? in.total_mass / total_area : Real(1))
                                 : in.density;
        for (int32_t i = 0; i < n; ++i)
            if (used[uint32_t(i)]) mass[uint32_t(i)] *= density;
    }
    const Real min_mass = in.min_mass > kSmallNumber ? in.min_mass : kSmallNumber;
    for (int32_t i = 0; i < n; ++i) {
        const Real m = mass[uint32_t(i)] > min_mass ? mass[uint32_t(i)] : min_mass;
        out_inv_mass[i] = kinematic[i] ? Real(0) : Real(1) / m;
    }
    return true;
}

}  // namespace cloth
}  // namespace ages
