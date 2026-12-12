// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/FullBodyIK/Source/PBIK/Private/Core/PBIKSolver.cpp, PBIKBody.cpp, PBIKConstraint.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/pbik/solver.hpp"

#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace pbik {

using anim::quat_from_to;
using anim::quat_inverse;
using anim::quat_nlerp;
using anim::quat_normalize;
using anim::quat_slerp;

namespace {

constexpr float kSmallNumber = 1e-8f;
constexpr float kKindaSmall = 1e-4f;

// Source constants: masses are bone lengths in centimetres times 100, floored at 0.5.
constexpr float kGlobalUnits = 100.0f;
constexpr float kMinMass = 0.5f;

float circular_ease_out(float x) { return dmath::sqrt(1.0f - (x - 1.0f) * (x - 1.0f)); }

ages_vec3 plane_project(ages_vec3 v, ages_vec3 normal) { return v - normal * dmath::dot(v, normal); }

float signed_angle(ages_vec3 from, ages_vec3 to, ages_vec3 axis)
{
    const float angle = anim::det_acos(dmath::dot(from, to));
    return dmath::dot(dmath::cross(from, to), axis) >= 0.0f ? angle : -angle;
}

}  // namespace

// Best-fit rotation taking the initial point set onto the current one
// (Mueller et al., "A robust method to extract the rotational part of deformations").
ages_quat rotation_from_deformed_points(const ages_vec3* initial, const ages_vec3* current, uint32_t count,
                                        ages_vec3* initial_centroid, ages_vec3* current_centroid)
{
    if (count <= 1) {
        *initial_centroid = count == 1 ? initial[0] : ages_vec3{};
        *current_centroid = count == 1 ? current[0] : ages_vec3{};
        return dmath::quat_identity();
    }
    ages_vec3 ci = {}, cc = {};
    for (uint32_t i = 0; i < count; ++i) {
        ci += initial[i];
        cc += current[i];
    }
    ci *= 1.0f / float(count);
    cc *= 1.0f / float(count);
    *initial_centroid = ci;
    *current_centroid = cc;

    ages_quat q = dmath::quat_identity();
    for (int32_t iteration = 0; iteration < 50; ++iteration) {
        ages_vec3 omega = {};
        float scale = 0.0f;
        for (uint32_t i = 0; i < count; ++i) {
            const ages_vec3 p = q * dmath::normalize(initial[i] - ci);
            const ages_vec3 t = dmath::normalize(current[i] - cc);
            omega += dmath::cross(p, t);
            scale += dmath::dot(p, t);
        }
        omega *= 1.0f / (anim::absf(scale) + kSmallNumber);
        const float angle = dmath::length(omega);
        if (angle < kSmallNumber) break;
        q = quat_normalize(dmath::quat_axis_angle(omega * (1.0f / angle), angle) * q);
    }
    return q;
}

ages_quat scale_rotation_axes(const anim::Space& space, ages_quat rotation, const float alphas[3])
{
    float pitch, yaw, roll;
    anim::quat_to_euler_bone_local(to_forward_right_up(space, rotation), &pitch, &yaw, &roll);
    return from_forward_right_up(space, anim::euler_bone_local(pitch * alphas[AGES_AXIS_RIGHT],
                                                               yaw * alphas[AGES_AXIS_UP],
                                                               roll * alphas[AGES_AXIS_FORWARD]));
}

void Solver::set_host(Host host, const anim::Space& space)
{
    bones_.init(host);
    bodies_.init(host);
    effectors_.init(host);
    pins_.init(host);
    joints_.init(host);
    space_ = space;
    root_ = -1;
    ready_ = false;
}

int32_t Solver::add_bone(int32_t parent, ages_vec3 position, ages_quat rotation, bool is_solver_root)
{
    const int32_t index = int32_t(bones_.size());
    if (parent < -1 || parent >= index) return -1;
    Bone bone = {};
    bone.parent = parent;
    bone.position = position;
    bone.rotation = rotation;
    bone.local_rotation_from_input = dmath::quat_identity();
    bone.body = bone.first_child = bone.next_sibling = bone.effector = -1;
    bone.is_solver_root = is_solver_root ? 1u : 0u;
    if (!bones_.push(bone)) return -1;
    return index;
}

int32_t Solver::add_effector(int32_t bone)
{
    if (bone < 0 || uint32_t(bone) >= bones_.size() || effectors_.size() >= kMaxEffectors) return -1;
    Effector effector = {};
    effector.bone = bone;
    effector.settings = EffectorSettings();
    effector.position_goal = effector.position_orig = effector.position_final = bones_[bone].position;
    effector.rotation_goal = effector.rotation_orig = effector.rotation_final = bones_[bone].rotation;
    effector.chain_root_body = -1;
    effector.chain_depth_initialized_with = -1;
    const int32_t index = int32_t(effectors_.size());
    if (!effectors_.push(effector)) return -1;
    bones_[bone].effector = index;
    return index;
}

bool Solver::init()
{
    ready_ = false;
    if (!init_bones() || !init_bodies() || !init_constraints()) return false;
    ready_ = true;
    return true;
}

bool Solver::init_bones()
{
    if (bones_.empty() || effectors_.empty()) return false;
    root_ = -1;
    for (uint32_t i = 0; i < bones_.size(); ++i) {
        if (!bones_[i].is_solver_root) continue;
        if (root_ >= 0) return false;
        root_ = int32_t(i);
    }
    if (root_ < 0) return false;

    for (uint32_t i = 0; i < bones_.size(); ++i) {
        Bone& bone = bones_[i];
        bone.is_part_of_solved_branch = bone.is_solver_root ||
                                        (bone.parent >= 0 && bones_[bone.parent].is_part_of_solved_branch);
    }
    for (const Effector& effector : effectors_) {
        for (int32_t b = effector.bone; b >= 0; b = bones_[b].parent) {
            bones_[b].is_solved = 1;
            if (bones_[b].is_solver_root) break;
        }
    }
    // Solved-children lists, in ascending bone order.
    for (uint32_t i = bones_.size(); i-- > 0;) {
        Bone& child = bones_[i];
        if (!child.is_solved || child.parent < 0) continue;
        child.next_sibling = bones_[child.parent].first_child;
        bones_[child.parent].first_child = int32_t(i);
    }
    for (Bone& bone : bones_) {
        const bool branches = bone.first_child >= 0 && bones_[bone.first_child].next_sibling >= 0;
        bone.is_sub_root = branches || bone.is_solver_root || bone.effector >= 0;
    }
    return true;
}

bool Solver::init_bodies()
{
    bodies_.clear();
    for (const Effector& effector : effectors_) {
        int32_t next = effector.bone;
        for (;;) {
            const int32_t body_bone = bones_[next].is_solver_root ? next : bones_[next].parent;
            if (body_bone < 0) return false;  // effector is not on or below the solver root
            if (bones_[body_bone].body < 0) {
                Body body = {};
                body.bone = body_bone;
                body.joint = BoneSettings();
                body.effector = -1;
                if (!bodies_.push(body)) return false;
                bones_[body_bone].body = int32_t(bodies_.size() - 1);
            }
            next = body_bone;
            if (next == root_) break;
        }
    }
    for (Body& body : bodies_) {
        update_transform_and_mass(body);
        body.bones_to_root = 0;
        for (int32_t b = body.bone; b >= 0 && b != root_; b = bones_[b].parent) ++body.bones_to_root;
    }
    // Leaf to root: stable ascending sort by depth, then reversed.
    for (uint32_t i = 1; i < bodies_.size(); ++i) {
        const Body body = bodies_[i];
        uint32_t j = i;
        for (; j > 0 && bodies_[j - 1].bones_to_root > body.bones_to_root; --j) bodies_[j] = bodies_[j - 1];
        bodies_[j] = body;
    }
    for (uint32_t i = 0, j = bodies_.size(); j > i + 1; ++i, --j) {
        const Body swap = bodies_[i];
        bodies_[i] = bodies_[j - 1];
        bodies_[j - 1] = swap;
    }
    for (uint32_t i = 0; i < bodies_.size(); ++i) bones_[bodies_[i].bone].body = int32_t(i);
    return true;
}

bool Solver::init_constraints()
{
    pins_.clear();
    joints_.clear();
    for (uint32_t i = 0; i < effectors_.size(); ++i) {
        const Effector& effector = effectors_[i];
        const Bone& bone = bones_[effector.bone];
        const int32_t body_bone = bone.is_solver_root ? effector.bone : bone.parent;
        if (body_bone < 0) return false;
        PinConstraint pin = {};
        pin.body = bones_[body_bone].body;
        pin.bone = effector.bone;
        pin.alpha = 1.0f;
        const Body& body = bodies_[pin.body];
        pin.pin_point_local = quat_inverse(body.rotation) * (bone.position - body.position);
        pin.goal_position = bone.position;
        if (!pins_.push(pin)) return false;
        bodies_[pin.body].effector = int32_t(i);
    }
    for (uint32_t i = 0; i < bodies_.size(); ++i) {
        const Body& child = bodies_[i];
        const int32_t parent_bone = bones_[child.bone].parent;
        if (parent_bone < 0 || bones_[parent_bone].body < 0) continue;  // root
        JointConstraint joint = {};
        joint.a = bones_[parent_bone].body;
        joint.b = int32_t(i);
        const Body& a = bodies_[joint.a];
        const ages_vec3 pin_point = bones_[child.bone].position;
        joint.pin_point_local_a = quat_inverse(a.rotation) * (pin_point - a.position);
        joint.pin_point_local_b = quat_inverse(child.rotation) * (pin_point - child.position);
        joint.x_orig = child.initial_rotation * ages_vec3{1.0f, 0.0f, 0.0f};  // AGES-AXIS-OK: bone-local axis
        joint.y_orig = child.initial_rotation * ages_vec3{0.0f, 1.0f, 0.0f};  // AGES-AXIS-OK: bone-local axis
        joint.z_orig = child.initial_rotation * ages_vec3{0.0f, 0.0f, 1.0f};  // AGES-AXIS-OK: bone-local axis
        if (!joints_.push(joint)) return false;
    }
    update_effector_depths(true);
    return true;
}

void Solver::update_effector_depths(bool force)
{
    bool dirty = false;
    has_sub_chains_ = false;
    for (const Effector& effector : effectors_) {
        if (force || effector.chain_depth_initialized_with != effector.settings.chain_depth) dirty = true;
        if (effector.settings.chain_depth > 0) has_sub_chains_ = true;
    }
    if (!dirty) return;
    for (Body& body : bodies_) body.part_of_sub_chain = body.locked_by_sub_solve = 0;
    for (Effector& effector : effectors_) update_effector_chain_state(effector);
}

void Solver::update_effector_chain_state(Effector& effector)
{
    effector.chain_root_body = -1;
    const int32_t max_depth = effector.settings.chain_depth;
    int32_t child = effector.bone;
    int32_t parent = bones_[child].parent;
    int32_t depth = 1;
    while (parent >= 0) {
        const Bone& bone = bones_[parent];
        if (!bone.is_solved) break;  // effector is on the solver root
        const bool at_any_root = bone.is_sub_root || bone.is_solver_root;
        const bool at_chain_root = max_depth > 0 ? depth > max_depth || at_any_root : at_any_root;
        if (at_chain_root) {
            effector.chain_root_body = bones_[child].body;
            break;
        }
        bodies_[bone.body].part_of_sub_chain = 1;
        ++depth;
        child = parent;
        parent = bone.parent;
    }
    effector.chain_depth_initialized_with = effector.settings.chain_depth;
}

void Solver::set_bone_settings(int32_t bone, const BoneSettings& settings)
{
    if (bone < 0 || uint32_t(bone) >= bones_.size() || bones_[bone].body < 0) return;
    bodies_[bones_[bone].body].joint = settings;
}

void Solver::set_bone_transform(int32_t bone, ages_vec3 position, ages_quat rotation)
{
    bones_[bone].position = position;
    bones_[bone].rotation = rotation;
}

void Solver::get_bone_transform(int32_t bone, ages_vec3* position, ages_quat* rotation) const
{
    *position = bones_[bone].position;
    *rotation = bones_[bone].rotation;
}

void Solver::set_effector_goal(int32_t effector, ages_vec3 position, ages_quat rotation,
                               const EffectorSettings& settings)
{
    Effector& e = effectors_[effector];
    e.settings = settings;
    e.position_goal = position;
    e.rotation_goal = rotation;
}

void Solver::update_bone_from_inputs(Bone& bone)
{
    if (!bone.is_part_of_solved_branch || bone.parent < 0) return;
    const Bone& parent = bones_[bone.parent];
    const ages_quat inverse = quat_inverse(parent.rotation);
    bone.local_position_from_input = inverse * (bone.position - parent.position);
    bone.local_rotation_from_input = inverse * bone.rotation;
    bone.length = dmath::length(bone.local_position_from_input);
}

void Solver::update_transform_and_mass(Body& body)
{
    const Bone& bone = bones_[body.bone];
    ages_vec3 centroid = bone.position;
    float mass = 0.0f;
    uint32_t children = 0;
    for (int32_t c = bone.first_child; c >= 0; c = bones_[c].next_sibling) {
        centroid += bones_[c].position;
        mass += dmath::distance(bone.position, bones_[c].position);
        ++children;
    }
    centroid *= 1.0f / (float(children) + 1.0f);
    body.mass = mass;
    body.position = centroid;
    body.rotation = body.initial_rotation = bone.rotation;
    body.bone_local_position = quat_inverse(bone.rotation) * (bone.position - centroid);
}

void Solver::update_body_from_inputs(Body& body, const SolverSettings& settings)
{
    update_transform_and_mass(body);
    const float mass_cm = body.mass / space_.cm(1.0f);
    body.inv_mass = 1.0f / anim::maxf(kMinMass, mass_cm * settings.mass_multiplier * kGlobalUnits);
}

void Solver::update_effector_from_inputs(uint32_t index, bool allow_stretch)
{
    Effector& e = effectors_[index];
    const Bone& bone = bones_[e.bone];
    e.position_orig = bone.position;
    e.rotation_orig = bone.rotation;
    e.position_final = dmath::lerp(e.position_orig, e.position_goal, e.settings.position_alpha);
    e.rotation_final = quat_slerp(e.rotation_orig, e.rotation_goal, e.settings.rotation_alpha);

    // With a pinned root, do not let an unreachable goal pull harder than the
    // chain can reach: it destabilizes the solve.
    const Body& root = bodies_[bones_[root_].body];
    if (root.inv_mass <= kSmallNumber && !allow_stretch) {
        float reach = 0.0f;
        for (int32_t b = e.bone; b >= 0 && !bones_[b].is_solver_root; b = bones_[b].parent) reach += bones_[b].length;
        const ages_vec3 delta = e.position_final - root.position;
        const float length = dmath::length(delta);
        if (length > reach && length > 0.0f) e.position_final = root.position + delta * (reach / length);
    }

    pins_[index].goal_position = e.position_final;
    pins_[index].alpha = e.settings.strength_alpha;

    e.dist_to_chain_root_in_input_pose = 0.0f;
    if (e.chain_root_body < 0) return;
    const Body& chain_root = bodies_[e.chain_root_body];
    const ages_vec3 sub_root = chain_root.effector >= 0 ? effectors_[chain_root.effector].position_orig
                                                        : chain_root.position;
    e.dist_to_chain_root_in_input_pose = dmath::distance(sub_root, bone.position);

    e.dist_to_chain_root_along_bones = 0.0f;
    for (int32_t b = e.bone; b >= 0 && bones_[b].body != e.chain_root_body; b = bones_[b].parent)
        e.dist_to_chain_root_along_bones += bones_[b].length;
}

void Solver::solve(const SolverSettings& settings)
{
    if (!ready_) return;
    settings_ = settings;
    for (Bone& bone : bones_) update_bone_from_inputs(bone);
    for (Body& body : bodies_) update_body_from_inputs(body, settings_);
    if (settings_.root_behavior == kRootPinToInput) bodies_[bones_[root_].body].inv_mass = 0.0f;
    update_effector_depths(false);
    for (uint32_t i = 0; i < effectors_.size(); ++i) update_effector_from_inputs(i, settings_.allow_stretch);

    // Constraints may see translated joint positions this frame.
    for (PinConstraint& pin : pins_) {
        const Body& body = bodies_[pin.body];
        pin.pin_point_local = quat_inverse(body.rotation) * (bones_[pin.bone].position - body.position);
    }
    for (JointConstraint& joint : joints_) {
        const Body& a = bodies_[joint.a];
        const Body& b = bodies_[joint.b];
        const ages_vec3 pin_point = bones_[b.bone].position;
        joint.pin_point_local_a = quat_inverse(a.rotation) * (pin_point - a.position);
        joint.pin_point_local_b = quat_inverse(b.rotation) * (pin_point - b.position);
    }

    apply_root_prepull(settings_);
    for (const Effector& effector : effectors_) apply_preferred_angles(effector);
    // Preferred angles introduce stretch; remove it before the first iteration.
    for (uint32_t i = joints_.size(); i-- > 0;) remove_stretch(joints_[i], 1.0f);
    apply_pull_chain_alpha(settings_.pull_chain_alpha);
    solve_constraints(settings_);
    update_bones_from_bodies();
}

void Solver::apply_root_prepull(const SolverSettings& settings)
{
    if (settings.root_behavior != kRootPrePull) return;
    ages_vec3 initial[kMaxEffectors], current[kMaxEffectors];
    const uint32_t count = effectors_.size();
    for (uint32_t i = 0; i < count; ++i) {
        initial[i] = effectors_[i].position_orig;
        current[i] = effectors_[i].position_final;
    }
    ages_vec3 initial_centroid, current_centroid;
    const ages_quat rotation =
        rotation_from_deformed_points(initial, current, count, &initial_centroid, &current_centroid);

    ages_vec3 position_offset =
        scale_space_axes(space_, current_centroid - initial_centroid, settings.prepull_position_axis_alpha);
    position_offset *= settings.prepull_position_alpha;

    const ages_quat scaled = scale_rotation_axes(space_, rotation, settings.prepull_rotation_axis_alpha);
    const ages_quat final_rotation = quat_nlerp(dmath::quat_identity(), scaled, settings.prepull_rotation_alpha);

    const Body& root = bodies_[bones_[root_].body];
    const ages_vec3 root_position = root.position;
    const ages_quat root_inverse = quat_inverse(root.rotation);
    const ages_vec3 new_root_position = root_position + position_offset;
    const ages_quat new_root_rotation = final_rotation * root.rotation;
    for (Body& body : bodies_) {
        const ages_vec3 local_position = root_inverse * (body.position - root_position);
        const ages_quat local_rotation = root_inverse * body.rotation;
        body.position = new_root_position + new_root_rotation * local_position;
        body.rotation = quat_normalize(new_root_rotation * local_rotation);
    }
}

// Bend squashed limbs toward their preferred angles so the solver picks that side.
void Solver::apply_preferred_angles(const Effector& effector)
{
    if (effector.chain_root_body < 0 || effector.dist_to_chain_root_in_input_pose <= kSmallNumber) return;
    const Body& chain_root = bodies_[effector.chain_root_body];
    const ages_vec3 sub_root = chain_root.effector >= 0 ? effectors_[chain_root.effector].position_final
                                                        : chain_root.position;
    const float current = dmath::distance(sub_root, effector.position_final);
    if (current >= effector.dist_to_chain_root_in_input_pose) return;  // stretched
    float squash = (effector.dist_to_chain_root_in_input_pose - current) / effector.dist_to_chain_root_in_input_pose;
    // The ease below is vertical at zero: it would turn the rounding noise of an
    // unmoved limb into a visible bend that differs between machines and units.
    if (!(squash > 1.0e-5f)) return;
    squash = circular_ease_out(anim::clampf(squash, 0.0f, 1.0f));
    if (squash <= kKindaSmall) return;

    const auto delta_angle = [](float preferred, float input) {
        if (anim::absf(preferred) <= kSmallNumber) return 0.0f;
        return anim::absf(preferred) > anim::absf(input) ? preferred - input : 0.0f;
    };

    for (int32_t b = bones_[effector.bone].parent; b >= 0 && bones_[b].is_solved; b = bones_[b].parent) {
        Body& body = bodies_[bones_[b].body];
        if (body.joint.use_preferred_angles) {
            const int32_t parent_bone = bones_[body.bone].parent;
            const Body* parent = parent_bone >= 0 && bones_[parent_bone].body >= 0 ? &bodies_[bones_[parent_bone].body]
                                                                                   : nullptr;
            const ages_quat current_local = parent ? quat_inverse(parent->rotation) * body.rotation : body.rotation;
            const ages_quat initial_local =
                parent ? quat_inverse(parent->initial_rotation) * body.initial_rotation : body.initial_rotation;
            float pitch, yaw, roll;
            anim::quat_to_euler_bone_local(current_local * quat_inverse(initial_local), &pitch, &yaw, &roll);
            const ages_quat delta = anim::euler_bone_local(
                delta_angle(body.joint.preferred_angles[1] * squash, pitch),
                delta_angle(body.joint.preferred_angles[2] * squash, yaw),
                delta_angle(body.joint.preferred_angles[0] * squash, roll));
            body.rotation = quat_normalize(body.rotation * delta);
        }
        if (bones_[b].body == effector.chain_root_body) return;
    }
}

void Solver::apply_pull_chain_alpha(float global_alpha)
{
    if (anim::absf(global_alpha) <= kSmallNumber) return;
    for (uint32_t e = 0; e < effectors_.size(); ++e) {
        const Effector& effector = effectors_[e];
        if (effector.chain_root_body < 0 || effector.dist_to_chain_root_along_bones < kSmallNumber ||
            effector.settings.pull_chain_alpha < kSmallNumber)
            continue;
        const Body& root = bodies_[effector.chain_root_body];
        ages_vec3 start = root.position + root.rotation * root.bone_local_position;
        if (root.effector >= 0) {
            const Effector& root_effector = effectors_[root.effector];
            start += root_effector.position_final - root_effector.position_orig;
        }
        const Body& pinned = bodies_[pins_[e].body];
        const ages_vec3 current_chain = pinned.position + pinned.rotation * pins_[e].pin_point_local - start;
        const ages_vec3 new_chain = effector.position_final - start;
        const float current_length = dmath::length(current_chain);
        const float new_length = dmath::length(new_chain);
        const ages_vec3 current_dir = dmath::normalize(current_chain);
        const ages_vec3 new_dir = dmath::normalize(new_chain);
        const float alpha = effector.settings.pull_chain_alpha * effector.settings.strength_alpha * global_alpha;
        const ages_quat rotation =
            quat_nlerp(dmath::quat_identity(), quat_from_to(current_dir, new_dir), alpha);
        const ages_vec3 translation = new_dir * ((new_length - current_length) * alpha);

        const float inverse_length = 1.0f / effector.dist_to_chain_root_along_bones;
        float distance = 0.0f;  // along bones from the effector
        int32_t previous = effector.bone;
        for (int32_t b = bones_[effector.bone].parent; b >= 0; b = bones_[b].parent) {
            const int32_t body_index = bones_[b].body;
            if (body_index < 0) break;
            Body& body = bodies_[body_index];
            if (!position_locked(body)) {
                body.position = start + rotation * (body.position - start);
                body.position += translation * (1.0f - distance * inverse_length);
            }
            if (!rotation_locked(body)) body.rotation = quat_normalize(rotation * body.rotation);
            if (body_index == effector.chain_root_body) break;
            distance += bones_[previous].length;
            previous = b;
        }
    }
}

bool Solver::position_locked(const Body& body) const
{
    return body.locked_by_sub_solve || body.inv_mass <= kSmallNumber ||
           anim::absf(body.joint.position_stiffness - 1.0f) <= kSmallNumber;
}

bool Solver::rotation_locked(const Body& body) const
{
    return body.locked_by_sub_solve || body.inv_mass <= kSmallNumber ||
           anim::absf(body.joint.rotation_stiffness - 1.0f) <= kSmallNumber;
}

// Equation 8 of "Detailed Rigid Body Simulation with XPBD". The source tunes this
// with lengths in centimetres.
void Solver::apply_push_to_rotate(Body& body, ages_vec3 push, ages_vec3 offset)
{
    if (rotation_locked(body)) return;
    const float to_cm = 1.0f / space_.cm(1.0f);
    const float lambda = body.inv_mass * (1.0f - body.joint.rotation_stiffness) * settings_.over_relaxation;
    const ages_vec3 omega = dmath::cross(offset * to_cm, push * to_cm) * lambda;
    apply_rotation_delta(body, quat_pure(omega));
}

void Solver::apply_position_delta(Body& body, ages_vec3 delta)
{
    if (position_locked(body)) return;
    body.position += delta * ((1.0f - body.joint.position_stiffness) * settings_.over_relaxation);
}

void Solver::apply_rotation_delta(Body& body, ages_quat delta)
{
    if (rotation_locked(body)) return;
    const float size = quat_size(delta);
    if (size > settings_.max_angle) delta = quat_scale(delta, settings_.max_angle / size);
    body.rotation = quat_add(body.rotation, quat_scale(delta * body.rotation, 0.5f));
}

void Solver::solve_pin(PinConstraint& pin)
{
    if (pin.alpha <= kKindaSmall) return;
    Body& body = bodies_[pin.body];
    ages_vec3 offset = body.rotation * pin.pin_point_local;
    ages_vec3 correction = (pin.goal_position - (body.position + offset)) * pin.alpha;
    apply_push_to_rotate(body, correction, offset);
    // Position stiffness is deliberately ignored here: pins must converge.
    body.rotation = quat_normalize(body.rotation);
    offset = body.rotation * pin.pin_point_local;
    correction = (pin.goal_position - (body.position + offset)) * pin.alpha;
    body.position += correction * settings_.over_relaxation;
}

void Solver::solve_joint(JointConstraint& joint)
{
    Body& a = bodies_[joint.a];
    Body& b = bodies_[joint.b];
    if (a.locked_by_sub_solve && b.locked_by_sub_solve) return;
    const float w = a.inv_mass + b.inv_mass;
    if (anim::absf(w) <= kSmallNumber) return;

    const ages_vec3 offset_a = a.rotation * joint.pin_point_local_a;
    const ages_vec3 offset_b = b.rotation * joint.pin_point_local_b;
    const ages_vec3 correction = (b.position + offset_b) - (a.position + offset_a);
    const ages_vec3 direction = correction * (1.0f / w);
    const ages_vec3 correct_a = direction * a.inv_mass;
    const ages_vec3 correct_b = direction * -b.inv_mass;

    apply_push_to_rotate(a, correct_a, offset_a);
    apply_push_to_rotate(b, correct_b, offset_b);
    a.rotation = quat_normalize(a.rotation);
    b.rotation = quat_normalize(b.rotation);
    update_joint_limits(joint);
    apply_position_delta(a, correct_a);
    apply_position_delta(b, correct_b);
    a.rotation = quat_normalize(a.rotation);
    b.rotation = quat_normalize(b.rotation);
}

void Solver::remove_stretch(const JointConstraint& joint, float percent)
{
    const Body& a = bodies_[joint.a];
    Body& b = bodies_[joint.b];
    const ages_vec3 on_a = a.position + a.rotation * joint.pin_point_local_a;
    const ages_vec3 on_b = b.position + b.rotation * joint.pin_point_local_b;
    b.position -= (on_b - on_a) * percent;
}

void Solver::update_joint_limits(JointConstraint& joint)
{
    Body& a = bodies_[joint.a];
    Body& b = bodies_[joint.b];
    BoneSettings& j = b.joint;
    if (j.limit_type[0] == kLimitFree && j.limit_type[1] == kLimitFree && j.limit_type[2] == kLimitFree) return;

    const float lock_threshold = anim::deg_to_rad(2.0f);
    bool locked[3];
    for (int i = 0; i < 3; ++i) {
        if (j.limit_max[i] < j.limit_min[i]) j.limit_max[i] = j.limit_min[i] + anim::deg_to_rad(1.0f);
        locked[i] = j.limit_type[i] == kLimitLocked ||
                    (j.limit_type[i] == kLimitLimited && j.limit_max[i] - j.limit_min[i] < lock_threshold);
    }

    if (locked[0] && locked[1] && locked[2]) {  // fixed joint
        const ages_quat original = a.initial_rotation * quat_inverse(b.initial_rotation);
        const ages_quat current = a.rotation * quat_inverse(b.rotation);
        const ages_quat delta = original * quat_inverse(current);
        if (in_final_pass_) {
            b.rotation = quat_normalize(quat_inverse(delta) * b.rotation);
            return;
        }
        apply_rotation_correction(joint, quat_pure(quat_vector(delta)));
        return;
    }

    const ages_quat a_delta = a.rotation * quat_inverse(a.initial_rotation);
    const ages_quat b_delta = b.rotation * quat_inverse(b.initial_rotation);
    if (!locked[0] && locked[1] && locked[2]) rotate_to_align_axes(joint, a_delta * joint.x_orig, b_delta * joint.x_orig);
    else if (locked[0] && !locked[1] && locked[2]) rotate_to_align_axes(joint, a_delta * joint.y_orig, b_delta * joint.y_orig);
    else if (locked[0] && locked[1] && !locked[2]) rotate_to_align_axes(joint, a_delta * joint.z_orig, b_delta * joint.z_orig);

    const bool limit_x = j.limit_type[0] == kLimitLimited && !locked[0];
    const bool limit_y = j.limit_type[1] == kLimitLimited && !locked[1];
    const bool limit_z = j.limit_type[2] == kLimitLimited && !locked[2];
    if (!limit_x && !limit_y && !limit_z) return;

    // Decompose with the rotations as they are after any hinge correction.
    const ages_quat a_now = a.rotation * quat_inverse(a.initial_rotation);
    const ages_quat b_now = b.rotation * quat_inverse(b.initial_rotation);
    const ages_vec3 xa = a_now * joint.x_orig, ya = a_now * joint.y_orig, za = a_now * joint.z_orig;
    const ages_vec3 yb = b_now * joint.y_orig, zb = b_now * joint.z_orig;
    const ages_vec3 zb_on_x = dmath::normalize(plane_project(zb, xa));
    const ages_vec3 zb_on_y = dmath::normalize(plane_project(zb, ya));
    const ages_vec3 yb_on_z = dmath::normalize(plane_project(yb, za));
    const float angle_x = signed_angle(za, zb_on_x, xa);
    const float angle_y = -signed_angle(za, zb_on_y, ya);
    const float angle_z = signed_angle(ya, yb_on_z, za);

    if (limit_x) rotate_within_limits(joint, j.limit_min[0], j.limit_max[0], angle_x, xa, zb_on_x, za);
    if (limit_y) rotate_within_limits(joint, j.limit_min[1], j.limit_max[1], angle_y, -ya, zb_on_y, za);
    if (limit_z) rotate_within_limits(joint, j.limit_min[2], j.limit_max[2], angle_z, za, yb_on_z, ya);
}

void Solver::apply_rotation_correction(JointConstraint& joint, ages_quat delta)
{
    Body& a = bodies_[joint.a];
    Body& b = bodies_[joint.b];
    apply_rotation_delta(a, quat_scale(delta, 1.0f - a.joint.rotation_stiffness));
    apply_rotation_delta(b, quat_scale(delta, -(1.0f - b.joint.rotation_stiffness)));
}

void Solver::rotate_to_align_axes(JointConstraint& joint, ages_vec3 axis_a, ages_vec3 axis_b)
{
    if (in_final_pass_) {
        Body& b = bodies_[joint.b];
        b.rotation = quat_normalize(quat_from_to(dmath::normalize(axis_b), dmath::normalize(axis_a)) * b.rotation);
        return;
    }
    const ages_vec3 cross = dmath::cross(axis_a, axis_b);
    if (dmath::length(cross) <= kSmallNumber) return;
    apply_rotation_correction(joint, quat_pure(cross));
}

void Solver::rotate_within_limits(JointConstraint& joint, float min_angle, float max_angle, float current,
                                  ages_vec3 rotation_axis, ages_vec3 current_vector, ages_vec3 reference_vector)
{
    const bool below = current < min_angle;
    const bool above = current > max_angle;
    if (!below && !above) return;
    const ages_quat target = dmath::quat_axis_angle(rotation_axis, below ? min_angle : max_angle);
    rotate_to_align_axes(joint, target * reference_vector, current_vector);
}

void Solver::constraint_pass(const SolverSettings& settings, int32_t iteration, int32_t max_iterations)
{
    for (PinConstraint& pin : pins_) solve_pin(pin);
    for (JointConstraint& joint : joints_) solve_joint(joint);
    if (iteration == max_iterations - 1) {  // force exact limits, root to leaf
        in_final_pass_ = true;
        for (uint32_t i = joints_.size(); i-- > 0;) {
            if (!bodies_[joints_[i].b].locked_by_sub_solve) update_joint_limits(joints_[i]);
        }
        in_final_pass_ = false;
    }
    if (!settings.allow_stretch) {
        const float amount = anim::minf(1.0f, float(iteration + 1) / (float(max_iterations) / 2.0f));
        for (uint32_t i = joints_.size(); i-- > 0;) remove_stretch(joints_[i], amount);
    }
}

void Solver::solve_constraints(const SolverSettings& settings)
{
    if (has_sub_chains_ && settings.sub_iterations > 0) {
        for (Body& body : bodies_) body.locked_by_sub_solve = !body.part_of_sub_chain;
        for (int32_t i = 0; i < settings.sub_iterations; ++i) constraint_pass(settings, i, settings.sub_iterations);
        for (Body& body : bodies_) body.locked_by_sub_solve = 0;
    }
    for (int32_t i = 0; i < settings.iterations; ++i) constraint_pass(settings, i, settings.iterations);
}

void Solver::update_bones_from_bodies()
{
    for (Bone& bone : bones_) {
        if (!bone.is_part_of_solved_branch) continue;
        if (!bone.is_solved && bone.parent >= 0) {  // leaf below a simulated bone
            const Bone& parent = bones_[bone.parent];
            bone.position = parent.position + parent.rotation * bone.local_position_from_input;
            bone.rotation = parent.rotation * bone.local_rotation_from_input;
            continue;
        }
        if (bone.body >= 0) {
            const Body& body = bodies_[bone.body];
            bone.position = body.position + body.rotation * body.bone_local_position;
            bone.rotation = body.rotation;
        }
        if (bone.effector < 0) continue;
        const Effector& effector = effectors_[bone.effector];
        if (bone.body < 0) {
            if (bone.parent >= 0) {
                const Bone& parent = bones_[bone.parent];
                bone.position = parent.position + parent.rotation * bone.local_position_from_input;
            } else {
                bone.position = effector.position_final;
            }
        }
        if (anim::absf(effector.settings.pin_rotation - 1.0f) <= kKindaSmall) {
            bone.rotation = effector.rotation_final;
        } else {
            const ages_quat without = bone.parent >= 0
                                          ? bones_[bone.parent].rotation * bone.local_rotation_from_input
                                          : bone.rotation;
            bone.rotation = quat_nlerp(without, effector.rotation_final,
                                       anim::clampf(effector.settings.pin_rotation, 0.0f, 1.0f));
        }
    }
}

}  // namespace pbik
}  // namespace retarget
}  // namespace ages
