// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/IKRetargetProcessor.cpp, IKRetargetOps.cpp (+ headers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_RETARGET_PROCESSOR_HPP
#define AGES_EPIC_RETARGET_PROCESSOR_HPP

#include "ages/core/blob.hpp"
#include "epic/rig/rig.hpp"

namespace ages {
namespace retarget {
namespace rt {

using anim::Space;
using anim::Transform;

/* ---- the resolved asset (all pointers borrowed) ----------------------------- */
struct PoseDef {
    uint32_t name_id;
    const ages_quat* offsets;  // [bone_count] LOCAL rotation deltas
    ages_vec3 root_offset;     // MODEL, applied to the pelvis
};

struct SideDef {
    const rig::RigDef* rig = nullptr;  // carries the skeleton
    const PoseDef* poses = nullptr;
    uint32_t pose_count = 0;
    uint32_t current_pose = 0;
    const char* const* chain_names = nullptr;  // [rig chain_count], for tools
};

// One op. `settings` is the kind's struct with its pointers zeroed; items are its
// per-chain (or per-pair) structs, item_chains[i] the target-rig chain of item i.
struct OpDef {
    int32_t kind = 0;
    uint32_t enabled = 0;
    int32_t parent = -1;
    uint32_t lod_threshold = 0;
    const void* settings = nullptr;
    uint32_t settings_size = 0;
    const void* items = nullptr;
    const int32_t* item_chains = nullptr;
    uint32_t item_count = 0;
    const int32_t* extra = nullptr;  // kind specific integers
    uint32_t extra_count = 0;
    const rig::RigDef* ik_rig = nullptr;  // RUN_IK: the rig whose solvers run
};

struct RetargetDef {
    SideDef side[2];                      // AGES_RT_SOURCE, AGES_RT_TARGET
    const int32_t* chain_map = nullptr;   // [target chain] source chain or -1
    const OpDef* ops = nullptr;
    uint32_t op_count = 0;
};

/* ---- per-instance resolved data ---------------------------------------------- */
struct ResolvedChain {
    uint32_t first;  // into the ChainSet arrays
    uint32_t count;
    int32_t parent;  // parent bone of the first chain bone, -1
    float length;
    Transform parent_initial;
};

// The chains of one rig resolved against one retarget pose, with working copies.
struct ChainSet {
    Array<ResolvedChain> chains;  // one per rig chain
    Array<int32_t> bones;
    Array<Transform> ref_global;
    Array<Transform> ref_local;
    Array<Transform> global;  // current (working)
    Array<Transform> local;   // current (working)
    Array<float> params;      // normalized length along the chain

    bool build(Host host, const rig::RigDef& rig, const Transform* ref_global_pose, const Transform* ref_local_pose);
};

// One skeleton with its current retarget pose.
struct Side {
    const rig::RigDef* rig = nullptr;
    Array<Transform> ref_local;
    Array<Transform> ref_global;
    ChainSet chains;
    int32_t pelvis = AGES_ANIM_NO_BONE;

    const anim::SkeletonView& skeleton() const { return rig->skeleton; }
    uint32_t bone_count() const { return rig->skeleton.bone_count; }
    const int32_t* parents() const { return rig->skeleton.parents; }
};

struct Goal {
    bool enabled;
    ages_vec3 position;  // MODEL
    ages_quat rotation;
    float position_alpha;
    float rotation_alpha;
};

// What goal ops see of the Run IK op they are children of.
struct IkTarget {
    const rig::RigDef* rig = nullptr;
    const ChainSet* chains = nullptr;        // rig's chains on the target retarget pose
    const int32_t* target_chain = nullptr;   // [rig chain] same-named target-rig chain or -1
    Goal* goals = nullptr;                   // [rig goal_count]
};

// What other ops read from the pelvis motion op.
struct PelvisInfo {
    float scale_factor = 1.0f;  // target pelvis height over source pelvis height
    float scale_horizontal = 1.0f, scale_vertical = 1.0f;
    float affect_ik_horizontal = 0.0f, affect_ik_vertical = 0.0f;
    ages_vec3 translation_delta = {0.0f, 0.0f, 0.0f};
};

// Everything an op may touch while running.
struct Context {
    Space space;
    const RetargetDef* def = nullptr;
    Side source, target;
    const Transform* source_pose = nullptr;  // current source MODEL pose, scaled
    Transform* out = nullptr;                // target MODEL pose being built
    Array<uint8_t> retargeted;               // [target bones]
    Array<uint8_t> mark;                     // scratch, [target bones]
    PelvisInfo pelvis;
    bool has_pelvis = false;
    float dt = 0.0f;
    // Curves of the current frame.
    const ages_curve_value* source_curves = nullptr;
    uint32_t source_curve_count = 0;
    ages_curve_value* target_curves = nullptr;
    uint32_t target_curve_capacity = 0;
    uint32_t target_curve_count = 0;  // capacity + 1 after an overflow
    const ages_transform* base_pose = nullptr;  // target LOCAL, may be null
};

struct OpType;  // epic/retarget/ops/ops.hpp

struct Op {
    const OpType* type = nullptr;
    void* data = nullptr;
    bool ready = false;
    bool active = false;
    bool was_running = false;
};

struct FrameIn {
    float dt;
    uint32_t lod;
    bool reset;
    const ages_transform* source_pose;
    const ages_curve_value* source_curves;
    uint32_t source_curve_count;
    const ages_transform* base_pose;
    ages_transform* target_pose;
    bool out_local;
    ages_curve_value* target_curves;
    uint32_t target_curve_capacity;
};

class Processor {
public:
    Processor() = default;
    ~Processor() { reset(); }
    Processor(const Processor&) = delete;
    Processor& operator=(const Processor&) = delete;

    // MAIN. `def` and everything it points at must outlive the processor.
    bool init(Host host, const Space& space, const RetargetDef& def);
    void reset();

    // MAIN. Runtime overrides. NOT_FOUND: no such op; UNSUPPORTED: the op has no
    // such parameter.
    ages_result set_op_enabled(uint32_t op, bool enabled);
    ages_result set_op_alpha(uint32_t op, float alpha);
    ages_result set_source_scale(float scale);

    // RANGE. Returns the number of target curves written (capacity + 1: overflow).
    uint32_t run(const FrameIn& frame);

    // The overrides and every op's history.
    bool save_state(BlobWriter& w) const;
    ages_result load_state(BlobReader& r);

private:
    bool build();  // resolves poses, chains and ops from the current overrides
    bool build_side(int32_t which);
    void release_ops();
    bool op_enabled(uint32_t index) const;
    float source_scale() const;  // the factor in force, 1 without a scale op
    void apply_source_scale(Transform* pose) const;
    void run_op(uint32_t index);

    Host host_;
    RetargetDef def_;
    Context context_;
    Array<Transform> source_work_;
    Array<Transform> target_work_;
    Array<Op> ops_;
    Array<float> alpha_override_;      // per op; < 0 = none
    Array<uint8_t> enabled_override_;  // per op; 0 = off, 1 = on, 2 = none
    float source_scale_override_ = 0.0f;  // 0 = none
    int32_t scale_op_ = -1;
    bool ready_ = false;
};

/* ---- skeleton helpers shared by the ops ------------------------------------- */
// Set bone's global transform and carry its descendants with it.
void set_global_and_children(const anim::SkeletonView& skeleton, Transform* global, uint8_t* mark, int32_t bone,
                             const Transform& value);
inline Transform parent_global(const anim::SkeletonView& skeleton, const Transform* global, int32_t bone)
{
    const int32_t parent = skeleton.parents[bone];
    return parent < 0 ? Transform() : global[parent];
}
// Pose of a chain at a normalized-length parameter.
Transform chain_at_param(const float* params, const Transform* transforms, uint32_t count, float param);
uint32_t chain_closest_to_param(const float* params, uint32_t count, float param);
float chain_length(const Transform* transforms, uint32_t count);

}  // namespace rt
}  // namespace retarget
}  // namespace ages

#endif
