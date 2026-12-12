// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AnimationCore/Public/TwoBoneIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// In-place bone controllers on a LOCAL pose. Targets are in model space. Only
// rotations change.
#ifndef AGES_ANIMGRAPH_EPIC_SKELETAL_CONTROL_HPP
#define AGES_ANIMGRAPH_EPIC_SKELETAL_CONTROL_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"

namespace ages {
namespace animgraph {

// Bends parent(parent(tip)) and parent(tip) so `tip` reaches `target`, the
// middle joint on the side of `pole`. The tip keeps its model rotation. Does
// nothing when the chain is shorter than two bones.
void two_bone_ik(const int32_t* parents, ages_transform* pose, int32_t tip, ages_vec3 target, ages_vec3 pole,
                 float alpha);

// Turns `bone` so its local `aim_axis` points at `target`, by at most
// `clamp_radians` (<= 0: no limit).
void look_at(const int32_t* parents, ages_transform* pose, int32_t bone, ages_vec3 target, ages_vec3 aim_axis,
             float clamp_radians, float alpha);

}  // namespace animgraph
}  // namespace ages

#endif
