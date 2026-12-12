// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Public/RetargetEditor/IKRetargeterPoseGenerator.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: works on the cooked retargeter, not on an editor controller.

#ifndef AGES_EPIC_POSE_GENERATOR_HPP
#define AGES_EPIC_POSE_GENERATOR_HPP

#include "epic/retarget/processor.hpp"

namespace ages {
namespace retarget {

// Aligns the current retarget pose of side `side` (AGES_RT_*) to the other side's.
// `offsets` takes [bones of that side] local rotation offsets, `root_offset` the
// pelvis offset. `method` is AGES_ALIGN_* other than MESH_TO_MESH.
ages_result generate_retarget_pose(Host host, const anim::Space& space, const rt::RetargetDef& def, int32_t side,
                                   int32_t method, uint32_t flags, ages_quat* offsets, ages_vec3* root_offset);

}  // namespace retarget
}  // namespace ages

#endif
