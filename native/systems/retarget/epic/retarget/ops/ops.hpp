// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Public/Retargeter/IKRetargetOps.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The op interface (a function table in place of virtual functions).

#ifndef AGES_EPIC_RETARGET_OPS_HPP
#define AGES_EPIC_RETARGET_OPS_HPP

#include "epic/retarget/processor.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

// Any entry may be null. `data` is the kind's runtime struct.
struct OpType {
    // MAIN. False: the op cannot run with this asset (missing chains, bones or
    // goals). *data may be set either way and is released by destroy.
    bool (*create)(Host host, Context& context, const OpDef& def, const IkTarget* parent, void** data);
    void (*destroy)(Host host, void* data);
    // Marks the target bones this op writes.
    void (*collect)(const Context& context, const void* data, uint8_t* retargeted);
    // After every op was created and the retargeted mask is complete.
    bool (*post_init)(Context& context, void* data);
    void (*before_children)(Context& context, void* data);
    void (*run)(Context& context, void* data, float alpha);
    void (*after_parent)(Context& context, void* data, float alpha);
    void (*reset)(void* data);  // drop history
    bool (*save)(const void* data, BlobWriter& w);
    ages_result (*load)(void* data, BlobReader& r);
    // Run IK: what its children work on.
    const IkTarget* (*ik_target)(const void* data);
    // The settings alpha, or null if the op has none.
    const float* (*alpha)(const OpDef& def);
};

extern const OpType kPelvisMotionOp;
extern const OpType kFkChainsOp;
extern const OpType kIkChainsOp;
extern const OpType kRunIkOp;
extern const OpType kRootMotionOp;
extern const OpType kCopyBasePoseOp;
extern const OpType kCurveRemapOp;
extern const OpType kPinBoneOp;
extern const OpType kSpeedPlantingOp;
extern const OpType kStrideWarpingOp;
extern const OpType kFloorConstraintOp;
extern const OpType kBlendToSourceOp;
extern const OpType kOffsetGoalsOp;
extern const OpType kScaleGoalsOp;
extern const OpType kStretchChainOp;
extern const OpType kAlignPoleOp;
extern const OpType kAdditivePoseOp;
extern const OpType kFilterBoneOp;

// Null for kinds that have no runtime part of their own.
const OpType* op_type(int32_t kind);

/* ---- shared by the ops ------------------------------------------------------ */
// The parent Run IK goal that serves a target-rig chain.
struct ChainGoal {
    int32_t ik_chain;      // in the IK rig's chains
    int32_t goal;          // in the IK rig's goals
    int32_t source_chain;  // the source chain mapped to the target chain
};
// False if the chain has no goal in the IK rig or no source chain mapped to it.
inline bool find_chain_goal(const Context& c, const IkTarget& ik, int32_t target_chain, ChainGoal* out)
{
    if (target_chain < 0 || c.def->chain_map[target_chain] < 0) return false;
    for (uint32_t i = 0; i < ik.rig->chain_count; ++i) {
        if (ik.target_chain[i] != target_chain || ik.rig->chains[i].goal < 0) continue;
        *out = {int32_t(i), ik.rig->chains[i].goal, c.def->chain_map[target_chain]};
        return true;
    }
    return false;
}
// Per-axis values given as horizontal and vertical weights.
inline ages_vec3 scale_horizontal_vertical(const Space& space, ages_vec3 v, float horizontal, float vertical)
{
    const float height = space.vertical(v);
    return (v - space.up() * height) * horizontal + space.up() * (height * vertical);
}

}  // namespace rt
}  // namespace retarget
}  // namespace ages

#endif
