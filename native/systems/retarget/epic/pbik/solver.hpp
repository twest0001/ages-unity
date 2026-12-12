// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/FullBodyIK/Source/PBIK/Public/Core/PBIKSolver.h, PBIKBody.h, PBIKConstraint.h, Engine/Plugins/Experimental/FullBodyIK/Source/PBIK/Public/PBIK_Shared.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_EPIC_RETARGET_PBIK_SOLVER_HPP
#define AGES_EPIC_RETARGET_PBIK_SOLVER_HPP

#include "ages/animcore/space.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace retarget {
namespace pbik {

constexpr uint32_t kMaxEffectors = 64;
constexpr int32_t kRootPrePull = 0;
constexpr int32_t kRootPinToInput = 1;
constexpr int32_t kRootFree = 2;
constexpr int32_t kLimitFree = 0;
constexpr int32_t kLimitLimited = 1;
constexpr int32_t kLimitLocked = 2;

struct EffectorSettings {
    float position_alpha = 1.0f;
    float rotation_alpha = 1.0f;
    float strength_alpha = 1.0f;
    int32_t chain_depth = 0;
    float pull_chain_alpha = 1.0f;
    float pin_rotation = 1.0f;
};

// Bone-local joint settings; limits and preferred angles are radians about the
// bone's own x, y, z.
struct BoneSettings {
    float rotation_stiffness = 0.0f;
    float position_stiffness = 0.0f;
    int32_t limit_type[3] = {kLimitFree, kLimitFree, kLimitFree};
    float limit_min[3] = {0.0f, 0.0f, 0.0f};
    float limit_max[3] = {0.0f, 0.0f, 0.0f};
    uint32_t use_preferred_angles = 0;
    float preferred_angles[3] = {0.0f, 0.0f, 0.0f};
};

// Per-axis arrays are indexed by AGES_AXIS_*.
struct SolverSettings {
    int32_t iterations = 20;
    int32_t sub_iterations = 0;
    float mass_multiplier = 1.0f;
    bool allow_stretch = false;
    int32_t root_behavior = kRootPrePull;
    float prepull_rotation_alpha = 0.0f;
    float prepull_rotation_axis_alpha[3] = {1.0f, 1.0f, 1.0f};
    float prepull_position_alpha = 1.0f;
    float prepull_position_axis_alpha[3] = {1.0f, 1.0f, 1.0f};
    float pull_chain_alpha = 1.0f;
    float max_angle = 0.52359877559829887f;
    float over_relaxation = 1.3f;
};

struct Bone {
    int32_t parent;
    ages_vec3 position;
    ages_quat rotation;
    ages_vec3 local_position_from_input;
    ages_quat local_rotation_from_input;
    int32_t body;
    int32_t first_child;   // solved children only
    int32_t next_sibling;
    int32_t effector;
    uint32_t is_solver_root;
    uint32_t is_solved;
    uint32_t is_sub_root;
    uint32_t is_part_of_solved_branch;
    float length;
};

struct Body {
    int32_t bone;
    BoneSettings joint;
    int32_t effector;
    ages_vec3 position;
    ages_quat rotation;
    ages_quat initial_rotation;
    ages_vec3 bone_local_position;
    float inv_mass;
    float mass;
    uint32_t locked_by_sub_solve;
    uint32_t part_of_sub_chain;
    int32_t bones_to_root;
};

struct Effector {
    int32_t bone;
    EffectorSettings settings;
    ages_vec3 position_final;
    ages_quat rotation_final;
    ages_vec3 position_orig;
    ages_quat rotation_orig;
    ages_vec3 position_goal;
    ages_quat rotation_goal;
    int32_t chain_root_body;
    int32_t chain_depth_initialized_with;
    float dist_to_chain_root_in_input_pose;
    float dist_to_chain_root_along_bones;
};

// Pulls the attached body to the effector goal (one per effector).
struct PinConstraint {
    int32_t body;
    int32_t bone;
    float alpha;
    ages_vec3 goal_position;
    ages_vec3 pin_point_local;
};

// Holds a child body to its parent body and enforces joint limits.
struct JointConstraint {
    int32_t a;
    int32_t b;
    ages_vec3 pin_point_local_a;
    ages_vec3 pin_point_local_b;
    ages_vec3 x_orig, y_orig, z_orig;
};

// Best-fit rotation (and centroids) taking one point set onto another.
ages_quat rotation_from_deformed_points(const ages_vec3* initial, const ages_vec3* current, uint32_t count,
                                        ages_vec3* initial_centroid, ages_vec3* current_centroid);

// Per-axis alphas (AGES_AXIS_*) applied to a rotation's roll (about forward),
// pitch (about right) and yaw (about up).
ages_quat scale_rotation_axes(const anim::Space& space, ages_quat rotation, const float alphas[3]);

// Build once (add bones, add effectors, init); solve() never allocates.
class Solver {
public:
    explicit Solver() = default;
    Solver(const Solver&) = delete;
    Solver& operator=(const Solver&) = delete;

    void set_host(Host host, const anim::Space& space);
    // Bones in topological order; parent -1 for roots. Returns the index or -1.
    int32_t add_bone(int32_t parent, ages_vec3 position, ages_quat rotation, bool is_solver_root);
    int32_t add_effector(int32_t bone);
    bool init();
    bool ready() const { return ready_; }

    uint32_t bone_count() const { return bones_.size(); }
    uint32_t effector_count() const { return effectors_.size(); }
    // Ignored for bones that are not simulated.
    void set_bone_settings(int32_t bone, const BoneSettings& settings);
    void set_bone_transform(int32_t bone, ages_vec3 position, ages_quat rotation);
    void get_bone_transform(int32_t bone, ages_vec3* position, ages_quat* rotation) const;
    void set_effector_goal(int32_t effector, ages_vec3 position, ages_quat rotation,
                           const EffectorSettings& settings);
    void solve(const SolverSettings& settings);

private:
    bool init_bones();
    bool init_bodies();
    bool init_constraints();
    void update_effector_depths(bool force);
    void update_effector_chain_state(Effector& effector);
    void update_bone_from_inputs(Bone& bone);
    void update_body_from_inputs(Body& body, const SolverSettings& settings);
    void update_transform_and_mass(Body& body);
    void update_effector_from_inputs(uint32_t index, bool allow_stretch);
    void apply_root_prepull(const SolverSettings& settings);
    void apply_preferred_angles(const Effector& effector);
    void apply_pull_chain_alpha(float global_alpha);
    void solve_constraints(const SolverSettings& settings);
    void constraint_pass(const SolverSettings& settings, int32_t iteration, int32_t max_iterations);
    void update_bones_from_bodies();

    bool position_locked(const Body& body) const;
    bool rotation_locked(const Body& body) const;
    void apply_push_to_rotate(Body& body, ages_vec3 push, ages_vec3 offset);
    void apply_position_delta(Body& body, ages_vec3 delta);
    void apply_rotation_delta(Body& body, ages_quat delta);
    void solve_pin(PinConstraint& pin);
    void solve_joint(JointConstraint& joint);
    void remove_stretch(const JointConstraint& joint, float percent);
    void update_joint_limits(JointConstraint& joint);
    void apply_rotation_correction(JointConstraint& joint, ages_quat delta);
    void rotate_to_align_axes(JointConstraint& joint, ages_vec3 axis_a, ages_vec3 axis_b);
    void rotate_within_limits(JointConstraint& joint, float min_angle, float max_angle, float current,
                              ages_vec3 rotation_axis, ages_vec3 current_vector, ages_vec3 reference_vector);

    Array<Bone> bones_;
    Array<Body> bodies_;
    Array<Effector> effectors_;
    Array<PinConstraint> pins_;
    Array<JointConstraint> joints_;
    anim::Space space_;
    SolverSettings settings_;
    int32_t root_ = -1;
    bool has_sub_chains_ = false;
    bool in_final_pass_ = false;
    bool ready_ = false;
};

}  // namespace pbik
}  // namespace retarget
}  // namespace ages

#endif
