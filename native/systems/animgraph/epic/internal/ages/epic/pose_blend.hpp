// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimationRuntime.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Pose blending: n-way, per-bone layered (branch filters) and additive. Poses are
// LOCAL ages_transform arrays in skeleton order, parents before children.
// Nothing here allocates; any thread.
#ifndef AGES_ANIMGRAPH_EPIC_POSE_BLEND_HPP
#define AGES_ANIMGRAPH_EPIC_POSE_BLEND_HPP

#include <stdint.h>
#include <stddef.h>

#include "ages/ages_animgraph.h"

namespace ages {
namespace animgraph {

// Which layer drives a bone, and how strongly.
struct BoneWeight {
    int32_t layer;
    float weight;
};

// out = sum of poses[i] * weights[i], rotations aligned to the same hemisphere
// and normalized. pose_count >= 1; weights are expected to sum to 1. `out` may
// not alias an input.
void blend_poses_together(const ages_transform* const* poses, const float* weights, uint32_t pose_count,
                          uint32_t bone_count, ages_transform* out);

// The mask of one LAYERED node from its branch filters. out: [bone_count].
void create_mask_weights(const int32_t* parents, uint32_t bone_count, const ages_ag_bone_filter* filters,
                         uint32_t filter_count, uint32_t node, BoneWeight* out);

// mask x each layer's weight (the per-frame weights). out may alias mask.
void scale_mask_weights(const BoneWeight* mask, const float* layer_weights, uint32_t layer_count,
                        uint32_t bone_count, BoneWeight* out);

// Per bone: base lerped toward layers[weights[bone].layer] by weights[bone].weight.
// With mesh_space, rotations are blended in model space; `scratch` then needs
// 3 * bone_count quaternions (else it may be null). `out` may alias base.
void blend_per_bone(const int32_t* parents, uint32_t bone_count, const ages_transform* base,
                    const ages_transform* const* layers, const BoneWeight* weights, bool mesh_space,
                    ages_quat* scratch, ages_transform* out);

// Adds `additive` onto `pose` with `weight`. With mesh_space, the additive's
// rotations are deltas in model space.
void accumulate_additive(const int32_t* parents, uint32_t bone_count, ages_transform* pose,
                         const ages_transform* additive, float weight, bool mesh_space);

}  // namespace animgraph
}  // namespace ages

#endif
