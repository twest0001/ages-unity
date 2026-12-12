// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDSoftBodyCollisionConstraint.h, PBDPlanarConstraints.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_CLOTH_BODY_COLLISION_HPP
#define AGES_CLOTH_BODY_COLLISION_HPP

#include "ages/cloth/colliders.hpp"
#include "ages/cloth/solver.hpp"
#include "ages/ages_plugin.h"

namespace ages {
namespace cloth {

// 5.9 FPBDSoftBodyCollisionConstraint (simple colliders) with its planar data. The
// scratch arrays hold one entry per particle and are sized on MAIN.
struct BodyCollision {
    CollisionSettings settings;
    Parallel parallel;              // set by the owner; default serial
    int32_t particle_capacity;
    uint8_t* has_planar;            // HasPlanarData
    Vec3* planar_positions;
    Vec3* planar_normals;
    Vec3* planar_velocities;
};

// MAIN. Allocates the per-particle scratch for `particle_count`.
bool body_collision_init(BodyCollision& self, const ages_host_api* host, int32_t particle_count);
void body_collision_free(BodyCollision& self, const ages_host_api* host);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_BODY_COLLISION_HPP
