// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDRigidsEvolutionGBF.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the parts of FPBDRigidsEvolutionGBF::AdvanceOneTimeStep as free functions.
#ifndef AGES_PHYS_EPIC_EVOLUTION_HPP
#define AGES_PHYS_EPIC_EVOLUTION_HPP

#include "world.hpp"

namespace ages {
namespace phys {

// ApplyKinematicTargets. step_fraction = 1 / (substeps left including this one).
void apply_kinematic_targets(World& world, Real dt, Real step_fraction);
// Integrate: forces, damping, speed limits, predicted P/Q for awake dynamic bodies.
void integrate_bodies(World& world, Real dt);
// World bounds and broadphase entries of every body that can move this substep.
void update_moving_bounds(World& world, Real dt);
// ParticleUpdatePosition: X = P, R = Q; sets kBodyMoved.
void update_positions(World& world);
// FRotation3::CalculateAngularVelocity.
Vec3 angular_velocity_between(const Rotation3& r0, const Rotation3& r1, Real dt);

}  // namespace phys
}  // namespace ages

#endif
