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
// Order as 5.9: CheckClothTeleport (distance, then rotation) only acts while no
// teleport is already requested; FillTeleportMode then adds the long-frame teleport.

#include "epic/solver/frame_rules.hpp"

namespace ages {
namespace cloth {

namespace {
constexpr float kMaxDeltaTimeTeleportMultiplier = 1.5f;   // p.Cloth.MaxDeltaTimeTeleportMultiplier
}

FrameRuleOutput apply_frame_rules(const FrameRuleInput& in)
{
    FrameRuleOutput out;
    out.delta_time = in.max_dt > 0.f && in.dt > in.max_dt ? in.max_dt : in.dt;

    uint32_t teleport = in.requested_teleport;
    if (!teleport && in.previous_reference && in.current_reference) {
        const uint32_t detected = in.reset_after_teleport ? 2u : 1u;
        if (in.distance_threshold > 0
            && (in.current_reference->translation - in.previous_reference->translation).size() > in.distance_threshold)
            teleport = detected;
        if (!teleport && in.rotation_threshold > 0) {
            Real angle = (in.previous_reference->rotation.inverse() * in.current_reference->rotation).get_angle();
            if (angle > kPi) angle = 2 * kPi - angle;
            if (angle > in.rotation_threshold) teleport = detected;
        }
    }
    if (!teleport && in.max_dt > 0.f && in.dt > in.max_dt * kMaxDeltaTimeTeleportMultiplier) teleport = 1;
    out.teleport = teleport;

    const float scale = in.velocity_scale < 0.f ? 0.f : (in.velocity_scale > 1.f ? 1.f : in.velocity_scale);
    out.velocity_scale = teleport == 0 && in.dt > 0.f ? scale * out.delta_time / in.dt : 0.f;
    return out;
}

RigidTransform3 reference_transform(const Instance& inst, const StepInput& in)
{
    RigidTransform3 t = in.component_to_world;
    if (inst.asset && inst.bone_map && inst.asset->reference_bone < uint32_t(inst.asset->bone_names.count)) {
        const uint32_t b = inst.bone_map[inst.asset->reference_bone];
        if (b < uint32_t(in.bone_count)) t = in.bone_transforms[b] * in.component_to_world;
    }
    t.scale = Vec3(1);
    return t;
}

}  // namespace cloth
}  // namespace ages
