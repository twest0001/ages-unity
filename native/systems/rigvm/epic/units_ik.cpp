// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/ControlRig/Source/ControlRig/Private/Units/Highlevel/Hierarchy/RigUnit_AimBone.cpp,
//           RigUnit_TwoBoneIKSimple.cpp, RigUnit_FABRIK.cpp, RigUnit_CCDIK.cpp, Private/Math/ControlRigMathLibrary.cpp (SolveBasicTwoBoneIK),
//           and the defaults in RigUnit_TwoBoneIKSimple.h, RigUnit_FABRIK.h and RigUnit_CCDIK.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Aim, two-bone IK, FABRIK and CCDIK. Targets are in rig model space; the source's optional
// target and pole spaces are not ported (feed them through get_transform).

#include "ages/animcore/space.hpp"
#include "ages/rigvm/vm.hpp"
#include "epic/anim/ccdik.hpp"
#include "epic/anim/fabrik.hpp"
#include "epic/anim/two_bone_ik.hpp"

namespace ages {
namespace rigvm {
namespace {

using namespace ages::anim;

constexpr float kSmall = 1e-8f;
constexpr float kNear = 1e-4f;

float unit01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
bool tiny(ages_vec3 v) { return dmath::dot(v, v) <= kNear * kNear; }
ages_vec3 axis_of(ages_quat q, ages_vec3 local) { return dmath::normalize(dmath::quat_rotate(q, local), local); }
ages_vec3 reject(ages_vec3 v, ages_vec3 unit_axis)
{
    return dmath::sub(v, dmath::scale(unit_axis, dmath::dot(v, unit_axis)));
}

int32_t element(const Node& n, uint32_t pin)
{
    const ages_rigvm_item_ref ref = n.get<ages_rigvm_item_ref>(pin);
    const int32_t e = n.ex->hierarchy->find(ref.kind, ref.name_id);
    if (e < 0) n.ex->warnings |= AGES_RIGVM_WARN_MISSING_ELEMENT;
    return e;
}

/* ---- aim ----------------------------------------------------------------------
 * operands: item, primary_axis, primary_target, primary_is_direction,
 * primary_weight, secondary_axis, secondary_target, secondary_is_direction,
 * secondary_weight, weight, propagate */
void aim(const Node& n)
{
    const int32_t e = element(n, 0);
    const float weight = n.get<float>(9);
    const float primary_weight = n.get<float>(4);
    const float secondary_weight = n.get<float>(8);
    if (e < 0 || weight <= kSmall || (primary_weight <= kSmall && secondary_weight <= kSmall)) return;

    Hierarchy& h = *n.ex->hierarchy;
    ages_transform result = h.model(e);
    const ages_vec3 primary_axis = n.get<ages_vec3>(1);

    if (primary_weight > kSmall) {
        ages_vec3 target = n.get<ages_vec3>(2);
        if (!n.get<uint32_t>(3)) target = dmath::sub(target, result.pos);
        if (!tiny(target) && !tiny(primary_axis)) {
            target = dmath::normalize(target, primary_axis);
            const ages_vec3 axis = axis_of(result.rot, primary_axis);
            const float t = primary_weight * weight;
            if (t < 1.0f - kSmall) target = dmath::normalize(dmath::lerp(axis, target, t), axis);
            result.rot = quat_from_to(axis, target) * result.rot;
        }
    }

    if (secondary_weight > kSmall) {
        ages_vec3 target = n.get<ages_vec3>(6);
        if (!n.get<uint32_t>(7)) target = dmath::sub(target, result.pos);
        const ages_vec3 secondary_axis = n.get<ages_vec3>(5);
        const bool has_primary = !tiny(primary_axis);
        ages_vec3 primary = primary_axis;
        if (has_primary) {
            primary = axis_of(result.rot, primary_axis);
            target = reject(target, primary);
        }
        if (!tiny(target) && !tiny(secondary_axis)) {
            target = dmath::normalize(target, secondary_axis);
            const ages_vec3 axis = axis_of(result.rot, secondary_axis);
            const float t = secondary_weight * weight;
            if (t < 1.0f - kSmall) target = dmath::normalize(dmath::lerp(axis, target, t), axis);
            ages_quat rotation;
            if (dmath::dot(axis, target) + 1.0f < kSmall && has_primary) {
                rotation = {primary.x, primary.y, primary.z, 0.0f};  // half a turn about the primary axis
            } else {
                rotation = quat_from_to(axis, target);
            }
            result.rot = rotation * result.rot;
        }
    }
    h.set_model(e, result, n.get<uint32_t>(10) != 0);
}

/* ---- two bone ------------------------------------------------------------------ */
// Turns `rotation` so its secondary axis leans towards `target`, by `weight`.
void lean(ages_quat& rotation, ages_vec3 secondary_axis, ages_vec3 target, ages_vec3 bone_dir, float weight)
{
    const ages_vec3 axis = dmath::quat_rotate(rotation, secondary_axis);
    if (tiny(target) || tiny(axis)) return;
    target = reject(target, bone_dir);
    if (tiny(target)) return;
    ages_quat turn = quat_from_to(dmath::normalize(axis, secondary_axis), dmath::normalize(target, secondary_axis));
    if (weight < 1.0f - 1e-4f) turn = quat_slerp(ages_quat{0.0f, 0.0f, 0.0f, 1.0f}, turn, unit01(weight));
    rotation = turn * rotation;
}

// Length of a segment from the initial pose, scaled as the bone is now.
float initial_length(Hierarchy& h, int32_t from, int32_t to)
{
    const ages_transform a = h.initial_model(from);
    const ages_transform b = h.initial_model(to);
    const ages_transform now = h.model(from);
    ages_vec3 scale = {1.0f, 1.0f, 1.0f};
    if (dmath::dot(a.scale, a.scale) > kSmall) {
        scale = {a.scale.x != 0.0f ? now.scale.x / a.scale.x : 0.0f,
                 a.scale.y != 0.0f ? now.scale.y / a.scale.y : 0.0f,
                 a.scale.z != 0.0f ? now.scale.z / a.scale.z : 0.0f};
    }
    const ages_vec3 d = dmath::sub(a.pos, b.pos);
    return dmath::length(ages_vec3{d.x * scale.x, d.y * scale.y, d.z * scale.z});
}

/* operands: item_a, item_b, effector_item, effector, primary_axis,
 * secondary_axis, secondary_weight, pole_vector, enable_stretch, stretch_start,
 * stretch_max, weight, length_a, length_b, propagate */
void two_bone_ik(const Node& n)
{
    const int32_t a = element(n, 0);
    const int32_t b = element(n, 1);
    if (a < 0 || b < 0) return;
    const int32_t c = element(n, 2);
    const float weight = n.get<float>(11);
    if (weight <= kSmall) return;

    Hierarchy& h = *n.ex->hierarchy;
    const ages_transform a0 = h.model(a);
    const ages_transform b0 = h.model(b);
    const ages_transform effector = n.get<ages_transform>(3);
    const ages_vec3 primary_axis = n.get<ages_vec3>(4);
    const ages_vec3 secondary_axis = n.get<ages_vec3>(5);
    const float secondary_weight = n.get<float>(6);
    const ages_vec3 pole = n.get<ages_vec3>(7);

    float length_a = n.get<float>(12);
    float length_b = n.get<float>(13);
    if (length_a < kSmall) length_a = initial_length(h, a, b);
    if (length_b < kSmall && c >= 0) length_b = initial_length(h, b, c);
    if (length_a < kSmall || length_b < kSmall) return;

    ages_transform ta = a0;
    ages_transform tb = a0;  // the source starts the middle bone from the first
    tb.pos = b0.pos;
    ages_transform tc = effector;

    ages_vec3 joint = b0.pos, end = effector.pos;
    ik::solve_two_bone(*n.ex->space, ta.pos, b0.pos, effector.pos, pole, effector.pos, &joint, &end, length_a,
                       length_b, n.get<uint32_t>(8) != 0, n.get<float>(9), n.get<float>(10));
    tb.pos = joint;
    tc.pos = end;

    const ages_vec3 root_pos = ta.pos;
    ages_vec3 first = dmath::sub(joint, root_pos);
    ages_vec3 axis = dmath::quat_rotate(ta.rot, primary_axis);
    bool extended = false;
    if (!tiny(first) && !tiny(axis)) {
        first = dmath::normalize(first, primary_axis);
        const ages_vec3 base = dmath::normalize(dmath::sub(end, root_pos), first);
        extended = absf(dmath::dot(base, first) - 1.0f) < 1e-4f;
        ta.rot = quat_from_to(dmath::normalize(axis, primary_axis), first) * ta.rot;
        if (secondary_weight > kSmall) {
            const ages_vec3 middle = dmath::scale(dmath::add(tc.pos, ta.pos), 0.5f);
            const ages_vec3 toward = extended ? dmath::sub(pole, root_pos) : dmath::sub(joint, middle);
            lean(ta.rot, secondary_axis, toward, first, secondary_weight);
        }
    }

    ages_vec3 second = dmath::sub(tc.pos, joint);
    axis = dmath::quat_rotate(tb.rot, primary_axis);
    if (!tiny(second) && !tiny(axis)) {
        second = dmath::normalize(second, primary_axis);
        tb.rot = quat_from_to(dmath::normalize(axis, primary_axis), second) * tb.rot;
        if (secondary_weight > kSmall) {
            const ages_vec3 middle = dmath::scale(dmath::add(tc.pos, ta.pos), 0.5f);
            const ages_vec3 toward = extended ? dmath::sub(pole, joint) : dmath::sub(joint, middle);
            lean(tb.rot, secondary_axis, toward, second, secondary_weight);
        }
    }

    if (weight < 1.0f - kSmall) {
        const ages_vec3 local_b = Transform::from(ta).inverse().transform_position(tb.pos);
        const ages_vec3 local_c = Transform::from(tb).inverse().transform_position(tc.pos);
        ta.rot = quat_slerp(a0.rot, ta.rot, weight);
        tb.rot = quat_slerp(b0.rot, tb.rot, weight);
        if (c >= 0) tc.rot = quat_slerp(h.model(c).rot, tc.rot, weight);
        tb.pos = Transform::from(ta).transform_position(local_b);
        tc.pos = Transform::from(tb).transform_position(local_c);
    }

    const bool propagate = n.get<uint32_t>(14) != 0;
    h.set_model(a, ta, propagate);
    h.set_model(b, tb, propagate);
    if (c >= 0) h.set_model(c, tc, propagate);
}

/* ---- FABRIK -------------------------------------------------------------------
 * operands: root_item, tip_item, effector, precision, max_iterations, weight,
 * propagate, set_effector_transform. The chain is the parents of the tip up to
 * the root. */
constexpr uint32_t kMaxChain = 64;

ages_transform lerp_transform(const ages_transform& a, const ages_transform& b, float t)
{
    ages_transform r = a;
    r.pos = dmath::lerp(a.pos, b.pos, t);
    r.rot = quat_slerp(a.rot, b.rot, t);
    r.scale = dmath::lerp(a.scale, b.scale, t);
    return r;
}

void fabrik(const Node& n)
{
    const int32_t root = element(n, 0);
    const int32_t tip = element(n, 1);
    const float weight = n.get<float>(5);
    if (root < 0 || tip < 0 || weight <= kSmall) return;
    Hierarchy& h = *n.ex->hierarchy;

    int32_t chain[kMaxChain];
    uint32_t count = 0;
    for (int32_t e = tip; e >= 0 && count < kMaxChain; e = h.parent(e)) {
        chain[count++] = e;
        if (e == root) break;
    }
    if (count < 2 || chain[count - 1] != root) {
        n.ex->warnings |= AGES_RIGVM_WARN_MISSING_ELEMENT;  // the tip is not below the root
        return;
    }
    for (uint32_t i = 0; i < count / 2; ++i) {
        const int32_t swap = chain[i];
        chain[i] = chain[count - 1 - i];
        chain[count - 1 - i] = swap;
    }

    ages_transform current[kMaxChain];
    ages_transform solved[kMaxChain];
    ages_vec3 positions[kMaxChain];
    float lengths[kMaxChain];
    float reach = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        current[i] = solved[i] = h.model(chain[i]);
        positions[i] = current[i].pos;
        lengths[i] = i ? dmath::length(dmath::sub(positions[i], positions[i - 1])) : 0.0f;
        reach += lengths[i];
    }

    const ages_transform effector = n.get<ages_transform>(2);
    float precision = n.get<float>(3);
    if (!(precision > 0.0f)) precision = n.ex->space->cm(1.0f);  // the source's 1 unit
    int32_t iterations = n.get<int32_t>(4);
    if (iterations > 1000) iterations = 1000;  // keeps the instruction budget meaningful
    const bool propagate = n.get<uint32_t>(6) != 0;
    const float t = unit01(weight);

    if (ik::solve_fabrik(positions, lengths, count, effector.pos, reach, precision, iterations)) {
        for (uint32_t i = 0; i + 1 < count; ++i) {
            const ages_vec3 before = dmath::normalize(dmath::sub(current[i + 1].pos, current[i].pos));
            const ages_vec3 after = dmath::normalize(dmath::sub(positions[i + 1], positions[i]));
            if (!tiny(before) && !tiny(after)) solved[i].rot = quat_from_to(before, after) * solved[i].rot;
            solved[i].pos = positions[i];
        }
        solved[count - 1].pos = positions[count - 1];
        // Read before writing: setting a parent moves the children.
        ages_transform result[kMaxChain];
        for (uint32_t i = 0; i < count; ++i) {
            result[i] = t < 1.0f - 1e-4f ? lerp_transform(current[i], solved[i], t) : solved[i];
        }
        for (uint32_t i = 0; i < count; ++i) h.set_model(chain[i], result[i], propagate);
    }
    if (n.get<uint32_t>(7)) {
        const ages_transform target =
            t < 1.0f - 1e-4f ? lerp_transform(h.model(tip), effector, t) : effector;
        h.set_model(tip, target, propagate);
    }
}

/* ---- CCDIK --------------------------------------------------------------------
 * operands: root_item, tip_item, effector, precision, max_iterations, weight,
 * start_from_tail, rotation_limit (radians per step), propagate. As in the
 * source, the root's parent is the fixed first link of the chain. Per-bone
 * limits are not ported, so the limit only caps each step. */
void ccdik(const Node& n)
{
    const int32_t root = element(n, 0);
    const int32_t tip = element(n, 1);
    const float weight = n.get<float>(5);
    if (root < 0 || tip < 0 || weight <= kSmall) return;
    Hierarchy& h = *n.ex->hierarchy;

    int32_t chain[kMaxChain + 1];
    uint32_t count = 0;
    for (int32_t e = tip; e >= 0 && count < kMaxChain; e = h.parent(e)) {
        chain[count++] = e;
        if (e == root) break;
    }
    if (count < 2 || chain[count - 1] != root) {
        n.ex->warnings |= AGES_RIGVM_WARN_MISSING_ELEMENT;  // the tip is not below the root
        return;
    }
    chain[count++] = h.parent(root);  // -1 for a root bone: an identity link that is not written
    for (uint32_t i = 0; i < count / 2; ++i) {
        const int32_t swap = chain[i];
        chain[i] = chain[count - 1 - i];
        chain[count - 1 - i] = swap;
    }

    ik::CcdLink links[kMaxChain + 1];
    float limits[kMaxChain + 1];
    const float limit = n.get<float>(7);
    for (uint32_t i = 0; i < count; ++i) {
        links[i].transform = chain[i] < 0 ? Transform::identity() : Transform::from(h.model(chain[i]));
        links[i].local = i ? links[i].transform.relative_to(links[i - 1].transform) : links[i].transform;
        limits[i] = limit > 0.0f ? limit : 0.0f;
    }

    const ages_transform effector = n.get<ages_transform>(2);
    float precision = n.get<float>(3);
    if (!(precision > 0.0f)) precision = n.ex->space->cm(1.0f);  // the source's 1 unit
    int32_t iterations = n.get<int32_t>(4);
    if (iterations > 1000) iterations = 1000;
    const bool from_tail = n.get<uint32_t>(6) != 0;
    const bool propagate = n.get<uint32_t>(8) != 0;
    const float t = unit01(weight);
    const bool full = t >= 1.0f - 1e-4f;

    if (ik::solve_ccd(links, count, effector.pos, precision, iterations, from_tail, false, limits)) {
        for (uint32_t i = 0; i < count; ++i) {
            if (chain[i] < 0) continue;
            const ages_transform solved = links[i].transform.to_ages();
            h.set_model(chain[i], full ? solved : lerp_transform(h.model(chain[i]), solved, t), propagate);
        }
    }
    h.set_model(tip, full ? effector : lerp_transform(h.model(tip), effector, t), propagate);
}

#define IN_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {}}
#define DEF_(name, type, ...) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {__VA_ARGS__}}
#define EXEC_IN_ {"exec", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_INPUT, 0, {}}
#define EXEC_OUT_ {"then", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_OUTPUT, 0, {}}
#define ONE_ 0x3f800000u

const PinDef kAim[] = {EXEC_IN_,
                       IN_("item", ITEM),
                       DEF_("primary_axis", VEC3, ONE_, 0, 0),
                       IN_("primary_target", VEC3),
                       IN_("primary_is_direction", BOOL),
                       DEF_("primary_weight", FLOAT, ONE_),
                       DEF_("secondary_axis", VEC3, 0, 0, ONE_),
                       IN_("secondary_target", VEC3),
                       IN_("secondary_is_direction", BOOL),
                       IN_("secondary_weight", FLOAT),
                       DEF_("weight", FLOAT, ONE_),
                       DEF_("propagate", BOOL, 1),
                       EXEC_OUT_};

// Primary X, secondary Y, pole (0,0,1), stretch 0.75 to 1.25.
const PinDef kTwoBone[] = {EXEC_IN_,
                           IN_("item_a", ITEM),
                           IN_("item_b", ITEM),
                           IN_("effector_item", ITEM),
                           DEF_("effector", TRANSFORM, 0, 0, 0, ONE_, 0, 0, 0, 0, ONE_, ONE_, ONE_, 0),
                           DEF_("primary_axis", VEC3, ONE_, 0, 0),
                           DEF_("secondary_axis", VEC3, 0, ONE_, 0),
                           DEF_("secondary_weight", FLOAT, ONE_),
                           DEF_("pole_vector", VEC3, 0, 0, ONE_),
                           IN_("enable_stretch", BOOL),
                           DEF_("stretch_start_ratio", FLOAT, 0x3f400000u),
                           DEF_("stretch_maximum_ratio", FLOAT, 0x3fa00000u),
                           DEF_("weight", FLOAT, ONE_),
                           IN_("item_a_length", FLOAT),
                           IN_("item_b_length", FLOAT),
                           DEF_("propagate", BOOL, 1),
                           EXEC_OUT_};

// Precision 0 means 1 cm; 10 iterations.
const PinDef kFabrik[] = {EXEC_IN_,
                          IN_("root_item", ITEM),
                          IN_("tip_item", ITEM),
                          DEF_("effector", TRANSFORM, 0, 0, 0, ONE_, 0, 0, 0, 0, ONE_, ONE_, ONE_, 0),
                          IN_("precision", FLOAT),
                          DEF_("max_iterations", INT, 10),
                          DEF_("weight", FLOAT, ONE_),
                          DEF_("propagate", BOOL, 1),
                          DEF_("set_effector_transform", BOOL, 1),
                          EXEC_OUT_};

// Precision 0 means 1 cm; 10 iterations; 30 degrees per step.
const PinDef kCcdik[] = {EXEC_IN_,
                         IN_("root_item", ITEM),
                         IN_("tip_item", ITEM),
                         DEF_("effector", TRANSFORM, 0, 0, 0, ONE_, 0, 0, 0, 0, ONE_, ONE_, ONE_, 0),
                         IN_("precision", FLOAT),
                         DEF_("max_iterations", INT, 10),
                         DEF_("weight", FLOAT, ONE_),
                         DEF_("start_from_tail", BOOL, 1),
                         DEF_("rotation_limit", FLOAT, 0x3f060a92u),
                         DEF_("propagate", BOOL, 1),
                         EXEC_OUT_};

#define NODE(name, pins, fn)                                                                               \
    {name, "Rig/IK", AGES_RIGVM_NODE_MUTABLE, 0, pins,                                                     \
     static_cast<uint32_t>(sizeof(pins) / sizeof(pins[0])), fn}

const NodeDef kNodes[] = {
    NODE("rig.aim", kAim, aim),
    NODE("rig.two_bone_ik", kTwoBone, two_bone_ik),
    NODE("rig.fabrik", kFabrik, fabrik),
    NODE("rig.ccdik", kCcdik, ccdik),
};

}  // namespace

NodeTable ik_nodes()
{
    return NodeTable{kNodes, static_cast<uint32_t>(sizeof(kNodes) / sizeof(kNodes[0]))};
}

}  // namespace rigvm
}  // namespace ages
