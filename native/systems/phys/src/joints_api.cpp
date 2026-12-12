// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The joint ABI: validation, unit conversion, storage, the collision filter,
// events, debug snapshot and the PJNT state. The solver behind
// joints_container_ops() is in epic/joint. See joints_api.hpp.
#include "joints_api.hpp"

#include <float.h>
#include <string.h>

#include "world.hpp"

namespace ages {
namespace phys {

namespace {

constexpr Real kOff = Real(FLT_MAX);   // 5.9's UE_MAX_FLT: no limit, no break, no event
constexpr uint32_t kKnownFlags = (AGES_PHYS_JOINT_DISABLED << 1) - 1;
constexpr uint32_t kKnownTargets = AGES_PHYS_TARGET_LINEAR_POSITION | AGES_PHYS_TARGET_LINEAR_VELOCITY |
                                   AGES_PHYS_TARGET_ANGULAR_POSITION | AGES_PHYS_TARGET_ANGULAR_VELOCITY;
constexpr int kTwist = int(JointAngularConstraintIndex::Twist);
constexpr int kSwing1 = int(JointAngularConstraintIndex::Swing1);
constexpr int kSwing2 = int(JointAngularConstraintIndex::Swing2);
constexpr Real kDegreesPerRadian = Real(57.29577951308232);

bool finite(float v) { return __builtin_isfinite(v); }
bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool non_negative(float v) { return finite(v) && v >= 0; }
bool non_negative(const ages_vec3& v) { return non_negative(v.x) && non_negative(v.y) && non_negative(v.z); }
bool fraction(float v) { return non_negative(v) && v <= 1; }
bool unit_quat(const ages_quat& q)
{
    if (!(finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w))) return false;
    const float sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return sq > 0.998f && sq < 1.002f;
}

bool valid_desc(const ages_phys_joint_desc& d)
{
    if (d.flags & ~kKnownFlags) return false;
    for (int i = 0; i < 3; ++i) {
        if (d.linear_motion[i] < AGES_PHYS_MOTION_FREE || d.linear_motion[i] > AGES_PHYS_MOTION_LOCKED) return false;
        if (d.angular_motion[i] < AGES_PHYS_MOTION_FREE || d.angular_motion[i] > AGES_PHYS_MOTION_LOCKED) return false;
    }
    if (d.linear_plasticity_type < AGES_PHYS_PLASTICITY_FREE || d.linear_plasticity_type > AGES_PHYS_PLASTICITY_GROW) {
        return false;
    }
    if (!unit_quat(d.frame0.rot) || !finite(d.frame0.pos) || !unit_quat(d.frame1.rot) || !finite(d.frame1.pos)) {
        return false;
    }
    if (!fraction(d.stiffness) || !fraction(d.linear_projection) || !fraction(d.angular_projection) ||
        !fraction(d.shock_propagation) || !fraction(d.parent_inv_mass_scale) || !fraction(d.linear_restitution) ||
        !fraction(d.twist_restitution) || !fraction(d.swing_restitution) || !fraction(d.contact_transfer_scale)) {
        return false;
    }
    return non_negative(d.linear_limit) && non_negative(d.angular_limits) && finite(d.teleport_distance) &&
           finite(d.teleport_angle) && non_negative(d.soft_linear_stiffness) &&
           non_negative(d.soft_linear_damping) && non_negative(d.soft_twist_stiffness) &&
           non_negative(d.soft_twist_damping) && non_negative(d.soft_swing_stiffness) &&
           non_negative(d.soft_swing_damping) && non_negative(d.linear_contact_distance) &&
           non_negative(d.twist_contact_distance) && non_negative(d.swing_contact_distance) &&
           finite(d.linear_drive_position) && finite(d.linear_drive_velocity) &&
           non_negative(d.linear_drive_stiffness) && non_negative(d.linear_drive_damping) &&
           non_negative(d.linear_drive_max_force) && unit_quat(d.angular_drive_position) &&
           finite(d.angular_drive_velocity) && non_negative(d.angular_drive_stiffness) &&
           non_negative(d.angular_drive_damping) && non_negative(d.angular_drive_max_torque) &&
           non_negative(d.linear_break_force) && non_negative(d.angular_break_torque) &&
           non_negative(d.linear_violation_threshold) && non_negative(d.angular_violation_threshold) &&
           non_negative(d.linear_plasticity_limit) && non_negative(d.angular_plasticity_limit);
}

RigidTransform3 frame_in(const Units& u, const ages_transform& t)
{
    RigidTransform3 f;
    f.translation = u.vec_in(t.pos);
    f.rotation = Units::rot_in(t.rot);
    return f;
}

Vec3 raw(const ages_vec3& v) { return Vec3(Real(v.x), Real(v.y), Real(v.z)); }
Real or_off(float v, Real scale) { return v > 0 ? Real(v) * scale : kOff; }

JointSettings settings_in(const Units& u, const ages_phys_joint_desc& d)
{
    const uint32_t f = d.flags;
    const Real k = u.k, k2 = u.k * u.k;
    JointSettings s;
    s.connector_transforms[0] = frame_in(u, d.frame0);
    s.connector_transforms[1] = frame_in(u, d.frame1);
    s.stiffness = d.stiffness;
    s.linear_projection = d.linear_projection;
    s.angular_projection = d.angular_projection;
    s.shock_propagation = d.shock_propagation;
    s.teleport_distance = d.teleport_distance > 0 ? u.length_in(d.teleport_distance) : 0;
    s.teleport_angle = d.teleport_angle > 0 ? Real(d.teleport_angle) : 0;
    s.parent_inv_mass_scale = d.parent_inv_mass_scale;
    s.collision_enabled = (f & AGES_PHYS_JOINT_COLLISION) != 0;
    s.projection_enabled = (f & AGES_PHYS_JOINT_PROJECTION) != 0;
    s.shock_propagation_enabled = (f & AGES_PHYS_JOINT_SHOCK_PROPAGATION) != 0;
    s.mass_conditioning_enabled = (f & AGES_PHYS_JOINT_MASS_CONDITIONING) != 0;
    s.use_linear_solver = (f & AGES_PHYS_JOINT_LINEAR_SOLVER) != 0;

    for (int i = 0; i < 3; ++i) s.linear_motion_types[i] = JointMotionType(d.linear_motion[i]);
    s.linear_limit = u.length_in(d.linear_limit);
    // The ABI lists twist, swing1, swing2; 5.9 indexes by frame axis (twist, swing2, swing1).
    s.angular_motion_types[kTwist] = JointMotionType(d.angular_motion[0]);
    s.angular_motion_types[kSwing1] = JointMotionType(d.angular_motion[1]);
    s.angular_motion_types[kSwing2] = JointMotionType(d.angular_motion[2]);
    s.angular_limits[kTwist] = d.angular_limits.x;
    s.angular_limits[kSwing1] = d.angular_limits.y;
    s.angular_limits[kSwing2] = d.angular_limits.z;

    s.soft_linear_limits_enabled = (f & AGES_PHYS_JOINT_SOFT_LINEAR) != 0;
    s.soft_twist_limits_enabled = (f & AGES_PHYS_JOINT_SOFT_TWIST) != 0;
    s.soft_swing_limits_enabled = (f & AGES_PHYS_JOINT_SOFT_SWING) != 0;
    const bool linear_accel = (f & AGES_PHYS_JOINT_SOFT_LINEAR_ACCEL) != 0;
    const bool angular_accel = (f & AGES_PHYS_JOINT_SOFT_ANGULAR_ACCEL) != 0;
    s.linear_soft_force_mode = linear_accel ? JointForceMode::Acceleration : JointForceMode::Force;
    s.angular_soft_force_mode = angular_accel ? JointForceMode::Acceleration : JointForceMode::Force;
    // Linear stiffness and damping are unit free; angular ones carry L^2 in force mode.
    const Real soft_angular = angular_accel ? 1 : k2;
    s.soft_linear_stiffness = d.soft_linear_stiffness;
    s.soft_linear_damping = d.soft_linear_damping;
    s.soft_twist_stiffness = Real(d.soft_twist_stiffness) * soft_angular;
    s.soft_twist_damping = Real(d.soft_twist_damping) * soft_angular;
    s.soft_swing_stiffness = Real(d.soft_swing_stiffness) * soft_angular;
    s.soft_swing_damping = Real(d.soft_swing_damping) * soft_angular;
    s.linear_restitution = d.linear_restitution;
    s.twist_restitution = d.twist_restitution;
    s.swing_restitution = d.swing_restitution;
    s.linear_contact_distance = u.length_in(d.linear_contact_distance);
    s.twist_contact_distance = d.twist_contact_distance;
    s.swing_contact_distance = d.swing_contact_distance;

    s.linear_drive_position_target = u.vec_in(d.linear_drive_position);
    s.linear_drive_velocity_target = u.vec_in(d.linear_drive_velocity);
    for (int i = 0; i < 3; ++i) {
        s.linear_position_drive_enabled[i] = (f & (AGES_PHYS_JOINT_LIN_POS_DRIVE_X << i)) != 0;
        s.linear_velocity_drive_enabled[i] = (f & (AGES_PHYS_JOINT_LIN_VEL_DRIVE_X << i)) != 0;
    }
    s.linear_drive_force_mode =
        (f & AGES_PHYS_JOINT_LIN_DRIVE_ACCEL) ? JointForceMode::Acceleration : JointForceMode::Force;
    s.linear_drive_stiffness = raw(d.linear_drive_stiffness);
    s.linear_drive_damping = raw(d.linear_drive_damping);
    s.linear_drive_max_force = Vec3(or_off(d.linear_drive_max_force.x, k), or_off(d.linear_drive_max_force.y, k),
                                    or_off(d.linear_drive_max_force.z, k));

    s.angular_drive_position_target = Units::rot_in(d.angular_drive_position);
    s.angular_drive_velocity_target = raw(d.angular_drive_velocity);
    s.angular_slerp_position_drive_enabled = (f & AGES_PHYS_JOINT_ANG_SLERP_POS) != 0;
    s.angular_slerp_velocity_drive_enabled = (f & AGES_PHYS_JOINT_ANG_SLERP_VEL) != 0;
    s.angular_twist_position_drive_enabled = (f & AGES_PHYS_JOINT_ANG_TWIST_POS) != 0;
    s.angular_twist_velocity_drive_enabled = (f & AGES_PHYS_JOINT_ANG_TWIST_VEL) != 0;
    s.angular_swing_position_drive_enabled = (f & AGES_PHYS_JOINT_ANG_SWING_POS) != 0;
    s.angular_swing_velocity_drive_enabled = (f & AGES_PHYS_JOINT_ANG_SWING_VEL) != 0;
    const bool drive_accel = (f & AGES_PHYS_JOINT_ANG_DRIVE_ACCEL) != 0;
    s.angular_drive_force_mode = drive_accel ? JointForceMode::Acceleration : JointForceMode::Force;
    // The ABI vectors are (twist, swing, slerp). The solver reads the SLerp values
    // from every element and the swing values from the two swing elements.
    const bool slerp = s.angular_slerp_position_drive_enabled || s.angular_slerp_velocity_drive_enabled;
    const Real drive_scale = drive_accel ? 1 : k2;
    const ages_vec3& st = d.angular_drive_stiffness;
    const ages_vec3& da = d.angular_drive_damping;
    const ages_vec3& mt = d.angular_drive_max_torque;
    for (int i = 0; i < 3; ++i) {
        const bool twist = i == kTwist;
        s.angular_drive_stiffness[i] = Real(slerp ? st.z : twist ? st.x : st.y) * drive_scale;
        s.angular_drive_damping[i] = Real(slerp ? da.z : twist ? da.x : da.y) * drive_scale;
        s.angular_drive_max_torque[i] = or_off(slerp ? mt.z : twist ? mt.x : mt.y, k2);
    }

    s.linear_break_force = or_off(d.linear_break_force, k);
    s.angular_break_torque = or_off(d.angular_break_torque, k2);
    s.linear_violation_callback_threshold = or_off(d.linear_violation_threshold, k);
    // 5.9 compares the angular violation in degrees.
    s.angular_violation_callback_threshold = or_off(d.angular_violation_threshold, kDegreesPerRadian);
    s.linear_plasticity_limit = or_off(d.linear_plasticity_limit, 1);
    s.linear_plasticity_type = PlasticityType(d.linear_plasticity_type);
    s.linear_plasticity_initial_distance_squared = kOff;
    s.angular_plasticity_limit = or_off(d.angular_plasticity_limit, 1);
    s.contact_transfer_scale = d.contact_transfer_scale;
    s.sanitize();
    return s;
}

// --- bodies of a joint ------------------------------------------------------------

uint32_t slot_of_id(uint64_t body) { return body ? HandlePool::index(body) : kJointNoBody; }

void wake_body(World& world, uint64_t id)
{
    const ages_phys_body body = {id};
    const uint32_t slot = id ? world.slot_of(body) : kNoBody;
    if (slot != kNoBody) world.wake(slot);
}

void wake_bodies(World& world, const Joint& j)
{
    wake_body(world, j.body0);
    wake_body(world, j.body1);
}

// --- the collision-off pair list ----------------------------------------------------

uint64_t pair_key(uint32_t a, uint32_t b)
{
    return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a;
}

uint32_t lower_bound(const Array<uint64_t>& keys, uint64_t key)
{
    uint32_t lo = 0, hi = keys.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (keys[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool lists_pair(const Joint& j) { return j.body1 && !j.settings.collision_enabled && !(j.flags & kJointBroken); }

// Rebuilt from the joints; cannot fail once no_collide has capacity for every joint.
void rebuild_no_collide(JointSet& set)
{
    set.no_collide.clear();
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        const Joint& j = set.joints[set.pool.index_at(i)];
        if (!lists_pair(j)) continue;
        const uint64_t key = pair_key(slot_of_id(j.body0), slot_of_id(j.body1));
        const uint32_t at = lower_bound(set.no_collide, key);
        set.no_collide.push(key);
        for (uint32_t k = set.no_collide.size() - 1; k > at; --k) set.no_collide[k] = set.no_collide[k - 1];
        set.no_collide[at] = key;
    }
}

Joint* find(JointSet& set, uint64_t id)
{
    return set.pool.valid(id) ? &set.joints[HandlePool::index(id)] : nullptr;
}
const Joint* find(const JointSet& set, uint64_t id)
{
    return set.pool.valid(id) ? &set.joints[HandlePool::index(id)] : nullptr;
}

uint32_t state_flags(const World& world, const Joint& j)
{
    uint32_t flags = 0;
    if (j.flags & kJointBroken) flags |= AGES_PHYS_JOINT_STATE_BROKEN;
    if (j.flags & kJointDisabled) flags |= AGES_PHYS_JOINT_STATE_DISABLED;
    bool dynamic = false, awake = false;
    const uint64_t bodies[2] = {j.body0, j.body1};
    for (const uint64_t id : bodies) {
        const ages_phys_body body = {id};
        const uint32_t slot = id ? world.slot_of(body) : kNoBody;
        if (slot == kNoBody || !world.is_dynamic(slot)) continue;
        dynamic = true;
        awake |= world.is_awake(slot);
    }
    if (dynamic && !awake) flags |= AGES_PHYS_JOINT_STATE_SLEEPING;
    return flags;
}

// --- state ------------------------------------------------------------------------

// Every field of JointSettings, in a fixed order, as save and load see it.
template <class Io>
bool settings_fields(Io&& io, JointSettings& s)
{
    bool ok = true;
    for (RigidTransform3& t : s.connector_transforms) {
        ok = ok && io.real(t.translation) && io.real(t.rotation);
    }
    ok = ok && io.real(s.stiffness) && io.real(s.linear_projection) && io.real(s.angular_projection) &&
         io.real(s.shock_propagation) && io.real(s.teleport_distance) && io.real(s.teleport_angle) &&
         io.real(s.parent_inv_mass_scale) && io.flag(s.collision_enabled) && io.flag(s.projection_enabled) &&
         io.flag(s.shock_propagation_enabled) && io.flag(s.mass_conditioning_enabled) &&
         io.flag(s.use_linear_solver);
    for (JointMotionType& m : s.linear_motion_types) ok = ok && io.choice(m, 3);
    ok = ok && io.real(s.linear_limit);
    for (JointMotionType& m : s.angular_motion_types) ok = ok && io.choice(m, 3);
    ok = ok && io.real(s.angular_limits) && io.flag(s.soft_linear_limits_enabled) &&
         io.flag(s.soft_twist_limits_enabled) && io.flag(s.soft_swing_limits_enabled) &&
         io.choice(s.linear_soft_force_mode, 2) && io.choice(s.angular_soft_force_mode, 2) &&
         io.real(s.soft_linear_stiffness) && io.real(s.soft_linear_damping) && io.real(s.soft_twist_stiffness) &&
         io.real(s.soft_twist_damping) && io.real(s.soft_swing_stiffness) && io.real(s.soft_swing_damping) &&
         io.real(s.linear_restitution) && io.real(s.twist_restitution) && io.real(s.swing_restitution) &&
         io.real(s.linear_contact_distance) && io.real(s.twist_contact_distance) &&
         io.real(s.swing_contact_distance) && io.real(s.linear_drive_position_target) &&
         io.real(s.linear_drive_velocity_target);
    for (bool& b : s.linear_position_drive_enabled) ok = ok && io.flag(b);
    for (bool& b : s.linear_velocity_drive_enabled) ok = ok && io.flag(b);
    return ok && io.choice(s.linear_drive_force_mode, 2) && io.real(s.linear_drive_stiffness) &&
           io.real(s.linear_drive_damping) && io.real(s.linear_drive_max_force) &&
           io.real(s.angular_drive_position_target) && io.real(s.angular_drive_velocity_target) &&
           io.flag(s.angular_slerp_position_drive_enabled) && io.flag(s.angular_slerp_velocity_drive_enabled) &&
           io.flag(s.angular_twist_position_drive_enabled) && io.flag(s.angular_twist_velocity_drive_enabled) &&
           io.flag(s.angular_swing_position_drive_enabled) && io.flag(s.angular_swing_velocity_drive_enabled) &&
           io.choice(s.angular_drive_force_mode, 2) && io.real(s.angular_drive_stiffness) &&
           io.real(s.angular_drive_damping) && io.real(s.angular_drive_max_torque) &&
           io.real(s.linear_break_force) && io.real(s.linear_violation_callback_threshold) &&
           io.real(s.linear_plasticity_limit) && io.choice(s.linear_plasticity_type, 3) &&
           io.real(s.linear_plasticity_initial_distance_squared) && io.real(s.angular_break_torque) &&
           io.real(s.angular_violation_callback_threshold) && io.real(s.angular_plasticity_limit) &&
           io.real(s.contact_transfer_scale);
}

struct Save {
    BlobWriter& w;
    bool real(const Real& v) { return w.put(v); }
    bool real(const Vec3& v) { return real(v.x) && real(v.y) && real(v.z); }
    bool real(const Rotation3& q) { return real(q.x) && real(q.y) && real(q.z) && real(q.w); }
    bool flag(const bool& b) { return w.put(uint8_t(b ? 1 : 0)); }
    template <class E>
    bool choice(const E& e, int32_t) { return w.put(int32_t(e)); }
};

struct Load {
    BlobReader& r;
    ages_result result = AGES_OK;

    template <class T>
    bool get(T& v)
    {
        if (result == AGES_OK) result = r.get(&v);
        return result == AGES_OK;
    }
    bool fail()
    {
        result = AGES_ERR_CORRUPT_DATA;
        return false;
    }
    bool real(Real& v)
    {
        if (!get(v)) return false;
        return __builtin_isfinite(v) ? true : fail();
    }
    bool real(Vec3& v) { return real(v.x) && real(v.y) && real(v.z); }
    bool real(Rotation3& q) { return real(q.x) && real(q.y) && real(q.z) && real(q.w); }
    bool flag(bool& b)
    {
        uint8_t v = 0;
        if (!get(v)) return false;
        b = v != 0;
        return v <= 1 ? true : fail();
    }
    template <class E>
    bool choice(E& e, int32_t count)
    {
        int32_t v = 0;
        if (!get(v)) return false;
        if (v < 0 || v >= count) return fail();
        e = E(v);
        return true;
    }
};

}  // namespace

JointSet* joints_new(const ages_host_api* host)
{
    JointSet* set = Host(host).create<JointSet>();
    if (!set) return nullptr;
    set->host = Host(host);
    set->pool.init(set->host);
    set->joints.init(set->host);
    set->no_collide.init(set->host);
    return set;
}

void joints_delete(JointSet* set)
{
    if (!set) return;
    const Host host = set->host;
    host.destroy(set);
}

ages_result joints_create(JointSet& set, World& world, const ages_phys_joint_desc* desc, ages_phys_joint* out_joint)
{
    if (!out_joint) return AGES_ERR_INVALID_ARG;
    out_joint->id = AGES_NULL_ID;
    if (!desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_PHYS_JOINT_DESC_VERSION) return AGES_ERR_VERSION;
    if (!valid_desc(*desc)) return AGES_ERR_INVALID_ARG;
    const uint32_t slot0 = world.slot_of(desc->body0);
    const uint32_t slot1 = desc->body1.id ? world.slot_of(desc->body1) : kJointNoBody;
    if (slot0 == kNoBody || (desc->body1.id && slot1 == kNoBody)) return AGES_ERR_INVALID_HANDLE;
    if (slot0 == slot1 || world.body_config[slot0].type == AGES_PHYS_BODY_STATIC) return AGES_ERR_INVALID_ARG;

    if (!set.no_collide.reserve(set.pool.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = set.pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    if (set.pool.slot_count() > set.joints.size() && !set.joints.resize(set.pool.slot_count())) {
        set.pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Joint& j = set.joints[HandlePool::index(id)];
    memset(static_cast<void*>(&j), 0, sizeof(j));
    j.settings = settings_in(world.ctx->units, *desc);
    j.body0 = desc->body0.id;
    j.body1 = desc->body1.id;
    j.user = desc->user;
    j.flags = (desc->flags & AGES_PHYS_JOINT_DISABLED) ? kJointDisabled : 0;
    if (lists_pair(j)) rebuild_no_collide(set);
    wake_bodies(world, j);
    out_joint->id = id;
    return AGES_OK;
}

ages_result joints_destroy(JointSet& set, World& world, ages_phys_joint joint)
{
    Joint* j = find(set, joint.id);
    if (!j) return AGES_ERR_INVALID_HANDLE;
    wake_bodies(world, *j);
    set.pool.free(joint.id);
    rebuild_no_collide(set);
    return AGES_OK;
}

ages_result joints_set(JointSet& set, World& world, ages_phys_joint joint, const ages_phys_joint_desc* desc)
{
    Joint* j = find(set, joint.id);
    if (!j) return AGES_ERR_INVALID_HANDLE;
    if (!desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_PHYS_JOINT_DESC_VERSION) return AGES_ERR_VERSION;
    if (!valid_desc(*desc) || desc->body0.id != j->body0 || desc->body1.id != j->body1) return AGES_ERR_INVALID_ARG;
    j->settings = settings_in(world.ctx->units, *desc);
    j->user = desc->user;
    // A broken joint stays broken (5.9: SetConstraintEnabled does not repair it).
    if (!(j->flags & kJointBroken)) {
        j->flags &= ~kJointDisabled;
        if (desc->flags & AGES_PHYS_JOINT_DISABLED) j->flags |= kJointDisabled;
    }
    rebuild_no_collide(set);
    wake_bodies(world, *j);
    return AGES_OK;
}

ages_result joints_set_targets(JointSet& set, World& world, const ages_phys_joint_target* targets, uint32_t count)
{
    if (count && !targets) return AGES_ERR_INVALID_ARG;
    const Units& u = world.ctx->units;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_phys_joint_target& t = targets[i];
        Joint* j = find(set, t.joint.id);
        ages_result error = AGES_OK;
        if (!j) {
            error = AGES_ERR_INVALID_HANDLE;
        } else if ((t.mask & ~kKnownTargets) ||
                   ((t.mask & AGES_PHYS_TARGET_LINEAR_POSITION) && !finite(t.linear_position)) ||
                   ((t.mask & AGES_PHYS_TARGET_LINEAR_VELOCITY) && !finite(t.linear_velocity)) ||
                   ((t.mask & AGES_PHYS_TARGET_ANGULAR_POSITION) && !unit_quat(t.angular_position)) ||
                   ((t.mask & AGES_PHYS_TARGET_ANGULAR_VELOCITY) && !finite(t.angular_velocity))) {
            error = AGES_ERR_INVALID_ARG;
        }
        if (error != AGES_OK) {
            if (result == AGES_OK) result = error;
            continue;
        }
        JointSettings& s = j->settings;
        bool changed = false;
        const auto assign = [&changed](auto& dst, const auto& value) {
            if (memcmp(&dst, &value, sizeof(dst)) != 0) {
                dst = value;
                changed = true;
            }
        };
        if (t.mask & AGES_PHYS_TARGET_LINEAR_POSITION) {
            assign(s.linear_drive_position_target, u.vec_in(t.linear_position));
        }
        if (t.mask & AGES_PHYS_TARGET_LINEAR_VELOCITY) {
            assign(s.linear_drive_velocity_target, u.vec_in(t.linear_velocity));
        }
        if (t.mask & AGES_PHYS_TARGET_ANGULAR_POSITION) {
            assign(s.angular_drive_position_target, Units::rot_in(t.angular_position));
        }
        if (t.mask & AGES_PHYS_TARGET_ANGULAR_VELOCITY) {
            assign(s.angular_drive_velocity_target, raw(t.angular_velocity));
        }
        // Hosts send targets every frame; only a new target wakes the bodies.
        if (changed) wake_bodies(world, *j);
    }
    return result;
}

ages_result joints_get_state(const JointSet& set, const World& world, const ages_phys_joint* joints, uint32_t count,
                             ages_phys_joint_state* out_states)
{
    if (count && (!joints || !out_states)) return AGES_ERR_INVALID_ARG;
    const Units& u = world.ctx->units;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_phys_joint_state out = {};
        const Joint* j = find(set, joints[i].id);
        if (j) {
            out.linear_impulse = u.vec_out(j->linear_impulse);
            out.angular_impulse = u.vec_k2_out(j->angular_impulse);
            out.flags = state_flags(world, *j);
        } else {
            result = AGES_ERR_INVALID_HANDLE;
        }
        out_states[i] = out;
    }
    return result;
}

void joints_on_body_destroyed(JointSet& set, World& world, uint32_t body_slot)
{
    bool any = false;
    for (uint32_t i = set.pool.size(); i-- > 0;) {
        const uint32_t index = set.pool.index_at(i);
        const Joint& j = set.joints[index];
        if (slot_of_id(j.body0) != body_slot && slot_of_id(j.body1) != body_slot) continue;
        wake_bodies(world, j);
        set.pool.free(set.pool.id_of_index(index));
        any = true;
    }
    if (any) rebuild_no_collide(set);
}

void joints_shift_origin(JointSet& set, const Vec3& offset_internal)
{
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        Joint& j = set.joints[set.pool.index_at(i)];
        if (!j.body1) j.settings.connector_transforms[1].translation -= offset_internal;
    }
}

uint32_t joints_count(const JointSet& set) { return set.pool.size(); }

bool joints_collision_disabled(const JointSet& set, uint32_t body_slot0, uint32_t body_slot1)
{
    const uint64_t key = pair_key(body_slot0, body_slot1);
    const uint32_t at = lower_bound(set.no_collide, key);
    return at < set.no_collide.size() && set.no_collide[at] == key;
}

void joints_conditioning_extents(const JointSet& set, uint32_t body_slot, const Vec3& co_m, const Rotation3& ro_m,
                                 Vec3& io_extents)
{
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        const Joint& j = set.joints[set.pool.index_at(i)];
        if (j.flags & kJointDisabled) continue;
        const int side = slot_of_id(j.body0) == body_slot ? 0 : slot_of_id(j.body1) == body_slot ? 1 : -1;
        if (side < 0) continue;
        const JointSettings& s = j.settings;
        bool linear_free = true;
        for (int a = 0; a < 3; ++a) {
            linear_free &= s.linear_motion_types[a] == JointMotionType::Free && !s.linear_position_drive_enabled[a];
        }
        if (linear_free) continue;
        const Vec3 arm = ro_m.unrotate_vector(s.connector_transforms[side].translation - co_m);
        for (int a = 0; a < 3; ++a) {
            const Real v = arm[a] < 0 ? -arm[a] : arm[a];
            if (v > io_extents[a]) io_extents[a] = v;
        }
    }
}

uint32_t joints_index_count(const JointSet& set) { return set.joints.size(); }

bool joints_edge(const JointSet& set, uint32_t index, JointEdge& out)
{
    if (set.pool.id_of_index(index) == AGES_NULL_ID) return false;
    const Joint& j = set.joints[index];
    out.body_slot0 = slot_of_id(j.body0);
    out.body_slot1 = slot_of_id(j.body1);
    out.enabled = !(j.flags & kJointDisabled);
    return true;
}

void joints_collect_events(JointSet& set, JointEventSink& sink)
{
    bool broke = false;
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        const uint32_t index = set.pool.index_at(i);
        Joint& j = set.joints[index];
        if (!(j.flags & (kJointBreakPending | kJointViolatePending))) continue;
        const ages_phys_joint handle = {set.pool.id_at(i)};
        if (j.flags & kJointViolatePending) {
            sink.emit(sink.user, AGES_PHYS_EVENT_JOINT_VIOLATION, handle, slot_of_id(j.body0), slot_of_id(j.body1));
        }
        if (j.flags & kJointBreakPending) {
            broke = true;
            sink.emit(sink.user, AGES_PHYS_EVENT_JOINT_BROKEN, handle, slot_of_id(j.body0), slot_of_id(j.body1));
        }
        j.flags &= ~(kJointBreakPending | kJointViolatePending);
    }
    if (broke) rebuild_no_collide(set);
}

uint64_t joints_debug(const JointSet& set, const World& world, const ages_view* joints)
{
    const Units& u = world.ctx->units;
    const uint64_t total = set.pool.size();
    if (!joints || !joints->data || joints->stride < sizeof(ages_phys_debug_joint)) return total;
    for (uint64_t i = 0; i < total && i < joints->count; ++i) {
        const Joint& j = set.joints[set.pool.index_at(uint32_t(i))];
        ages_phys_debug_joint out = {};
        out.joint.id = set.pool.id_at(uint32_t(i));
        out.state = state_flags(world, j);
        const uint64_t bodies[2] = {j.body0, j.body1};
        ages_transform* frames[2] = {&out.frame0, &out.frame1};
        for (int side = 0; side < 2; ++side) {
            RigidTransform3 t = j.settings.connector_transforms[side];
            const ages_phys_body body = {bodies[side]};
            const uint32_t slot = bodies[side] ? world.slot_of(body) : kNoBody;
            if (slot != kNoBody) t = t * world.actor_transform(slot);
            frames[side]->pos = u.vec_out(t.translation);
            frames[side]->rot = Units::rot_out(t.rotation);
            frames[side]->scale = ages_vec3{1, 1, 1};
        }
        memcpy(static_cast<uint8_t*>(joints->data) + size_t(i) * joints->stride, &out, sizeof(out));
    }
    return total;
}

bool joints_save(const JointSet& set, const World&, BlobWriter& writer)
{
    if (!set.pool.save(writer)) return false;
    Save io{writer};
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        Joint j;
        memcpy(static_cast<void*>(&j), &set.joints[set.pool.index_at(i)], sizeof(j));
        if (!(writer.put(j.body0) && writer.put(j.body1) && writer.put(j.user) && writer.put(j.flags) &&
              settings_fields(io, j.settings) && io.real(j.linear_impulse) && io.real(j.angular_impulse))) {
            return false;
        }
    }
    return true;
}

ages_result joints_load(JointSet& set, World& world, BlobReader& reader)
{
    set.joints.clear();
    set.no_collide.clear();
    const ages_result pool = set.pool.load(reader);
    if (AGES_FAILED(pool)) return pool;
    const auto fail = [&set](ages_result r) {
        set.pool.clear();
        set.joints.clear();
        set.no_collide.clear();
        return r;
    };
    if (!set.joints.resize(set.pool.slot_count()) || !set.no_collide.reserve(set.pool.size())) {
        return fail(AGES_ERR_OUT_OF_MEMORY);
    }
    Load io{reader};
    for (uint32_t i = 0; i < set.pool.size(); ++i) {
        Joint& j = set.joints[set.pool.index_at(i)];
        j.settings = JointSettings();
        if (!(io.get(j.body0) && io.get(j.body1) && io.get(j.user) && io.get(j.flags) &&
              settings_fields(io, j.settings) && io.real(j.linear_impulse) && io.real(j.angular_impulse))) {
            return fail(io.result);
        }
        const ages_phys_body a = {j.body0}, b = {j.body1};
        if (world.slot_of(a) == kNoBody || (j.body1 && world.slot_of(b) == kNoBody) || j.body0 == j.body1 ||
            (j.flags & ~(kJointDisabled | kJointBroken | kJointBreakPending | kJointViolatePending))) {
            return fail(AGES_ERR_CORRUPT_DATA);
        }
    }
    rebuild_no_collide(set);
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
