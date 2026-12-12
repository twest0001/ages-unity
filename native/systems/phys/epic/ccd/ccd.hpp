// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/CCDUtilities.h
//           (FCCDManager, FCCDHelpers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: FCCDManager as two free functions over the World. The rewind runs before
// the midphase, so the normal narrowphase builds the manifolds at the rewound
// poses (5.9 rewinds after detection and rebuilds them). Only the default single
// iteration (ConstraintMaxProcessCount = 1, no CCD impulses) is ported.
#ifndef AGES_PHYS_EPIC_CCD_HPP
#define AGES_PHYS_EPIC_CCD_HPP

#include "world.hpp"

namespace ages {
namespace phys {

// BodyStatus bit, set from ccd_apply to ccd_project inside one substep only.
constexpr uint32_t kBodyCcdSwept = 1u << 16;

// MAIN, after update_moving_bounds and before the broadphase: rewinds the predicted
// position of bodies that would tunnel to their first time of impact.
ages_result ccd_apply(World& world, Real dt);
// MAIN, after the island solve and before update_positions: pushes remaining
// penetration of swept bodies out (FCCDManager::ProjectCCD).
void ccd_project(World& world, Real dt);

// Defined in epic/solver/midphase.cpp: whether the midphase would make a solid
// (not probe) contact for this shape pair. slot0 < slot1.
bool ccd_pair_filter(const World& world, uint32_t slot0, uint32_t shape0, uint32_t slot1, uint32_t shape1);

}  // namespace phys
}  // namespace ages

#endif
