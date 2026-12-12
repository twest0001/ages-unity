// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/blendshapes/BlendShapesImpl.cpp, animatedmaps/AnimatedMapsImpl.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Blend shape channel weights and animated map weights.

#include "ages/epic/ages_facerig_epic.h"

void ages_facerig_epic_blend_shapes(const ages_facerig_epic_rig* rig, uint32_t lod,
                                    const float* inputs, float* weights)
{
    for (uint32_t i = 0; i < rig->blend_shape_count; ++i) weights[i] = 0.0f;
    const uint32_t count = rig->blend_binding_count ? rig->lod_blend_binding_counts[lod] : 0u;
    for (uint32_t i = 0; i < count; ++i)
        weights[rig->blend_bindings[i].channel] = inputs[rig->blend_bindings[i].input];
}

void ages_facerig_epic_anim_maps(const ages_facerig_epic_rig* rig, uint32_t lod,
                                 const float* inputs, float* weights)
{
    const uint32_t rows = rig->map_row_count ? rig->lod_map_row_counts[lod] : 0u;
    ages_facerig_epic_map_forward(rig->map_rows, rows, inputs, weights, rig->anim_map_count);
}
