// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/ClothingSimulation.cpp
//   (FillDeltaSeconds, FillTeleportMode),
//   Engine/Source/Runtime/ClothingSystemRuntimeInterface/Private/ClothingSimulationTeleportHelpers.cpp
//   (CalculateClothingTeleport)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The per-frame rules in front of a step: dt clamp, induced velocity scale and
// teleport detection. AGES changes: the console variables are fixed at their 5.9
// defaults, and auto-teleport watches the asset's reference bone (ages_cloth.h)
// where 5.9 watches bone 0.
#ifndef AGES_CLOTH_FRAME_RULES_HPP
#define AGES_CLOTH_FRAME_RULES_HPP

#include "epic/solver/instance.hpp"

namespace ages {
namespace cloth {

struct FrameRuleInput {
    float dt = 0;                       // this frame, unclamped (seconds)
    float max_dt = 0;                   // 5.9 MaxPhysicsDeltaTime; 0 = no clamp, no auto-teleport
    float velocity_scale = 1;           // 5.9 ClothVelocityScale, clamped to [0, 1] here
    uint32_t requested_teleport = 0;    // 0 none, 1 teleport, 2 teleport and reset
    // Auto detection between two reference transforms; null previous = no history.
    const RigidTransform3* previous_reference = nullptr;
    const RigidTransform3* current_reference = nullptr;
    Real distance_threshold = 0;        // internal units; <= 0 off
    Real rotation_threshold = 0;        // radians; <= 0 off
    bool reset_after_teleport = false;  // 5.9 bResetAfterTeleport
};

struct FrameRuleOutput {
    float delta_time;       // clamped
    float velocity_scale;   // 0 on any teleport
    uint32_t teleport;
};

FrameRuleOutput apply_frame_rules(const FrameRuleInput& in);

// World transform (unit scale) of the cloth's reference space for one step.
RigidTransform3 reference_transform(const Instance& inst, const StepInput& in);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_FRAME_RULES_HPP
