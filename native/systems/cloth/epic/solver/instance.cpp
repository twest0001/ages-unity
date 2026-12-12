// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp (particle arrays),
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationSolver.cpp (AddParticles)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/solver/instance.hpp"

namespace ages {
namespace cloth {

bool Instance::resize_particles(uint32_t count)
{
    return x.resize(count) && v.resize(count) && v_prev.resize(count) && p_inv_m.resize(count) && m.resize(count)
        && inv_m.resize(count) && normals.resize(count) && old_animation_positions.resize(count)
        && animation_positions.resize(count) && interpolated_animation_positions.resize(count)
        && old_animation_normals.resize(count) && animation_normals.resize(count)
        && interpolated_animation_normals.resize(count) && animation_velocities.resize(count);
}

ages_result instance_init(Instance& inst, const LodView& lod, const ages_cloth_config& config)
{
    if (!inst.resize_particles(uint32_t(lod.particle_count))) return AGES_ERR_OUT_OF_MEMORY;
    int32_t kinematic = 0;
    for (int32_t i = 0; i < lod.particle_count; ++i) {
        const Vec3 p = lod.positions[i];
        inst.x[uint32_t(i)] = p;
        inst.p_inv_m[uint32_t(i)] = PAndInvM{p, lod.inv_mass[i]};
        inst.inv_m[uint32_t(i)] = lod.inv_mass[i];
        inst.normals[uint32_t(i)] = lod.normals[i];
        inst.m[uint32_t(i)] = lod.inv_mass[i] > 0 ? Real(1) / lod.inv_mass[i] : Real(0);
        inst.v[uint32_t(i)] = Vec3(0);
        inst.v_prev[uint32_t(i)] = Vec3(0);
        inst.animation_positions[uint32_t(i)] = p;
        inst.old_animation_positions[uint32_t(i)] = p;
        inst.interpolated_animation_positions[uint32_t(i)] = p;
        inst.animation_normals[uint32_t(i)] = lod.normals[i];
        inst.old_animation_normals[uint32_t(i)] = lod.normals[i];
        inst.interpolated_animation_normals[uint32_t(i)] = lod.normals[i];
        inst.animation_velocities[uint32_t(i)] = Vec3(0);
        if (lod.inv_mass[i] == Real(0)) ++kinematic;
    }
    inst.kinematic_count = kinematic;
    inst.has_state = 0;
    inst.lod = &lod;
    inst.config = &config;
    if (!constraints_build(inst.host, lod, config, inst.constraints)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

void instance_request_reset(Instance& inst) { inst.reset_requested = 1; }

uint64_t instance_state_bytes(const Instance& inst)
{
    const uint64_t n = uint64_t(inst.x.capacity());
    return n * (11 * sizeof(Vec3) + sizeof(PAndInvM) + 2 * sizeof(Real));
}

ParticlesRange Instance::particles()
{
    ParticlesRange r;
    r.size = particle_count();
    r._pad0 = 0;
    r.x = x.data();
    r.p_inv_m = p_inv_m.data();
    r.v = v.data();
    r.v_prev = v_prev.data();
    r.m = m.data();
    r.inv_m = inv_m.data();
    r.normals = normals.data();
    r.old_animation_positions = old_animation_positions.data();
    r.animation_positions = animation_positions.data();
    r.interpolated_animation_positions = interpolated_animation_positions.data();
    r.old_animation_normals = old_animation_normals.data();
    r.animation_normals = animation_normals.data();
    r.interpolated_animation_normals = interpolated_animation_normals.data();
    r.animation_velocities = animation_velocities.data();
    return r;
}

}  // namespace cloth
}  // namespace ages
