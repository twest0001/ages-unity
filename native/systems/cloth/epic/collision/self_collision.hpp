// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDTriangleMeshCollisions.h,
//   PBDCollisionSpringConstraintsBase.h, PBDTriangleMeshIntersections.h, PBDSelfCollisionSphereConstraints.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_CLOTH_SELF_COLLISION_HPP
#define AGES_CLOTH_SELF_COLLISION_HPP

#include "ages/cloth/colliders.hpp"
#include "ages/cloth/solver.hpp"
#include "ages/ages_plugin.h"

#include "colliders_api.hpp"

namespace ages {
namespace cloth {

struct SelfCollision;

// MAIN. Null when self-collision is off in `settings` or the mesh is empty;
// `failed` tells an allocation failure from that.
SelfCollision* self_collision_create(const ages_host_api* host, const LodView& lod, const Real* inv_m, const Vec3& up,
                                     const SelfCollisionSettings& settings, bool& failed);
void self_collision_destroy(SelfCollision* self);
void self_collision_set_settings(SelfCollision& self, const SelfCollisionSettings& settings);
SelfCollisionSettings self_collision_settings(const SelfCollision& self);
void self_collision_set_parallel(SelfCollision& self, const Parallel& par);
void self_collision_set_record_debug(SelfCollision& self, uint32_t record);
void self_collision_debug_lines(const SelfCollision& self, const DebugLineSink& sink);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_SELF_COLLISION_HPP
