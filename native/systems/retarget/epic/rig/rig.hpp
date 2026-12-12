// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Rig/IKRigProcessor.cpp, IKRigSkeleton.cpp,
//           Public/Rig/IKRigDataTypes.h, Public/Rig/Solvers/*.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_RETARGET_RIG_HPP
#define AGES_EPIC_RETARGET_RIG_HPP

#include "ages/ages_retarget.h"
#include "ages/epic/ages_retarget_defs.h"
#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/space.hpp"
#include "ages/core/array.hpp"
#include "epic/pbik/solver.hpp"

namespace ages {
namespace retarget {
namespace rig {

using anim::Space;
using anim::Transform;

struct Goal {
    uint32_t name_id;
    int32_t bone;
};

struct Chain {
    uint32_t name_id;
    int32_t start;
    int32_t end;
    int32_t goal;  // -1 = none
};

// settings points at the kind's ages_*_settings struct with its array pointers set.
struct SolverDef {
    int32_t kind;
    uint32_t enabled;
    const void* settings;
};

// A rig resolved against its skeleton. All pointers are borrowed.
struct RigDef {
    anim::SkeletonView skeleton;
    const Goal* goals = nullptr;
    uint32_t goal_count = 0;
    const Chain* chains = nullptr;
    uint32_t chain_count = 0;
    const SolverDef* solvers = nullptr;
    uint32_t solver_count = 0;
    int32_t retarget_root = AGES_ANIM_NO_BONE;
    const int32_t* excluded = nullptr;
    uint32_t excluded_count = 0;
};

// One goal for one solve. `active` false: the goal was not given or is disabled.
struct GoalInput {
    bool active;
    int32_t position_space;  // AGES_IK_SPACE_*
    int32_t rotation_space;
    float position_alpha;
    float rotation_alpha;
    ages_vec3 position;
    ages_quat rotation;
};

struct GoalState {
    bool active;
    ages_vec3 position;  // blended, MODEL
    ages_quat rotation;
};

struct LimbLink {
    ages_vec3 location;
    float length;
    int32_t bone;
    ages_vec3 link_axis_z;
    ages_vec3 real_bend_dir;  // hinge hysteresis, kept between frames
    ages_vec3 base_bend_dir;
};

// Working pose of one solve: model and parent-relative transforms, [bone_count].
struct Pose {
    Transform* global;
    Transform* local;
    uint8_t* mark;  // scratch, [bone_count]
};

// One solver of one instance. Everything it needs is allocated by init().
struct Solver {
    int32_t kind = 0;
    bool enabled = false;
    bool ready = false;
    union Settings {
        ages_fbik_settings fbik;
        ages_limb_solver_settings limb;
        ages_pole_solver_settings pole;
        ages_body_mover_settings body_mover;
        ages_set_transform_settings set_transform;
        ages_stretch_limb_settings stretch;
    } settings = {};
    Array<ages_fbik_goal_settings> fbik_goals;
    Array<ages_fbik_bone_settings> fbik_bones;
    Array<ages_goal_influence> influences;
    Array<int32_t> chain;      // bone indices, root first
    Array<int32_t> followers;  // other descendants of the chain, topological order
    Array<float> params;       // stretch limb: chain parameter per bone
    Array<float> rest_lengths;
    Array<ages_vec3> points;   // working positions, 3 * chain
    Array<LimbLink> links;     // limb solver, 3 * chain
    pbik::Solver* pbik = nullptr;
    int32_t effector_of_goal[AGES_RETARGET_MAX_GOALS] = {};  // fbik: goal settings index -> effector
    float limb_length = 0.0f;
};

class Processor {
public:
    Processor() = default;
    ~Processor() { reset(); }
    Processor(const Processor&) = delete;
    Processor& operator=(const Processor&) = delete;

    // MAIN. `def` pointers must outlive the processor.
    bool init(Host host, const Space& space, const RigDef& def);
    void reset();
    // MAIN. Replace one solver's settings (same kind). False on invalid settings.
    bool set_solver(uint32_t index, int32_t kind, uint32_t enabled, const void* settings);

    uint32_t bone_count() const { return def_.skeleton.bone_count; }
    uint32_t goal_count() const { return def_.goal_count; }
    uint32_t solver_count() const { return solver_count_; }
    Solver& solver(uint32_t i) { return solvers_[i]; }
    const Solver& solver(uint32_t i) const { return solvers_[i]; }

    // Resolves goals against the input pose and runs the solver stack.
    // pose->global holds the input and receives the result.
    // inputs: [goal_count]; goal_states: [goal_count] scratch.
    void solve(Pose* pose, const GoalInput* inputs, GoalState* goal_states, const Transform& world_from_model);

private:
    bool init_solver(Solver& s);

    Host host_;
    Space space_;
    RigDef def_;
    Solver* solvers_ = nullptr;
    uint32_t solver_count_ = 0;
};

/* ---- shared by the solvers -------------------------------------------------- */
struct SolveContext {
    const Space& space;
    const RigDef& def;
    const GoalState* goals;
};

inline void update_global_from_local(Pose& pose, const int32_t* parents, int32_t bone)
{
    const int32_t parent = parents[bone];
    pose.global[bone] = parent < 0 ? pose.local[bone] : pose.local[bone] * pose.global[parent];
}
inline void update_local_from_global(Pose& pose, const int32_t* parents, int32_t bone)
{
    const int32_t parent = parents[bone];
    pose.local[bone] = parent < 0 ? pose.global[bone] : pose.global[bone].relative_to(pose.global[parent]);
}
// Re-derive every descendant of `start` from its local transform.
void propagate_below(Pose& pose, const anim::SkeletonView& skeleton, int32_t start);
// out = bones from `start` to its descendant `end`. False if not a descendant chain.
bool build_chain(const anim::SkeletonView& skeleton, int32_t start, int32_t end, Array<int32_t>& out);
// out = descendants of chain[0] that are not in the chain, in topological order.
bool build_followers(const anim::SkeletonView& skeleton, const Array<int32_t>& chain, Array<int32_t>& out);

bool init_limb(Solver& s, const SolveContext& context);
void solve_limb(Solver& s, const SolveContext& context, Pose& pose);
bool init_pole(Solver& s, const SolveContext& context);
void solve_pole(Solver& s, const SolveContext& context, Pose& pose);
bool init_body_mover(Solver& s, const SolveContext& context);
void solve_body_mover(Solver& s, const SolveContext& context, Pose& pose);
bool init_set_transform(Solver& s, const SolveContext& context);
void solve_set_transform(Solver& s, const SolveContext& context, Pose& pose);
bool init_stretch_limb(Solver& s, const SolveContext& context);
void solve_stretch_limb(Solver& s, const SolveContext& context, Pose& pose);
bool init_full_body(Solver& s, const SolveContext& context, Host host);
void solve_full_body(Solver& s, const SolveContext& context, Pose& pose);

}  // namespace rig
}  // namespace retarget
}  // namespace ages

#endif
