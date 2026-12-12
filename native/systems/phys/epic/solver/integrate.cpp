// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDRigidsEvolutionGBF.cpp (Integrate,
//           ApplyKinematicTargets), Private/Chaos/Utilities.cpp (gyroscopic torque),
//           Public/Chaos/Rotation.h (CalculateAngularVelocity)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: particle views become the world's body columns; gravity is one world
// acceleration vector; no velocity-field inflation of bounds (5.9 default 0).
#include "evolution.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "parallel.hpp"

namespace ages {
namespace phys {
namespace {

constexpr Real kHackMaxAngularVelocity = 1000;   // rad/s (p.Chaos HackMaxAngularVelocity)
constexpr uint32_t kBodyGrain = 64;

bool same_vec(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool same_rot(const Rotation3& a, const Rotation3& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }

// FQuat::Slerp.
Rotation3 slerp(const Rotation3& a, const Rotation3& b, Real alpha)
{
    const Real raw = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    const Real cosom = raw < 0 ? -raw : raw;
    Real scale0 = 1 - alpha, scale1 = alpha;
    if (cosom < Real(0.9999)) {
        const Real omega = dm::acos(cosom);
        const Real inv_sin = Real(1) / dm::sin(omega);
        scale0 = dm::sin((1 - alpha) * omega) * inv_sin;
        scale1 = dm::sin(alpha * omega) * inv_sin;
    }
    if (raw < 0) scale1 = -scale1;
    return Rotation3(scale0 * a.x + scale1 * b.x, scale0 * a.y + scale1 * b.y, scale0 * a.z + scale1 * b.z,
                     scale0 * a.w + scale1 * b.w)
        .get_normalized();
}

// Implicit gyroscopic torque: one Newton step of the Euler equation in the
// mass frame.
Vec3 gyroscopic(const Vec3& w, const Rotation3& frame, const Vec3& inertia, Real dt)
{
    const Vec3 wb = frame.unrotate_vector(w);
    const Vec3 l = inertia * wb;
    const Vec3 f = Vec3::cross(wb, l) * dt;
    // J = I + (skew(wb) I - skew(I wb)) dt
    const Real j00 = inertia.x, j01 = (-wb.z * inertia.y + l.z) * dt, j02 = (wb.y * inertia.z - l.y) * dt;
    const Real j10 = (wb.z * inertia.x - l.z) * dt, j11 = inertia.y, j12 = (-wb.x * inertia.z + l.x) * dt;
    const Real j20 = (-wb.y * inertia.x + l.y) * dt, j21 = (wb.x * inertia.y - l.x) * dt, j22 = inertia.z;
    const Real c00 = j11 * j22 - j12 * j21, c01 = j12 * j20 - j10 * j22, c02 = j10 * j21 - j11 * j20;
    const Real det = j00 * c00 + j01 * c01 + j02 * c02;
    if (!(det > Real(1.e-12) || det < Real(-1.e-12))) return w;
    const Real inv = Real(1) / det;
    const Real c10 = j02 * j21 - j01 * j22, c11 = j00 * j22 - j02 * j20, c12 = j01 * j20 - j00 * j21;
    const Real c20 = j01 * j12 - j02 * j11, c21 = j02 * j10 - j00 * j12, c22 = j00 * j11 - j01 * j10;
    const Vec3 x((c00 * f.x + c10 * f.y + c20 * f.z) * inv, (c01 * f.x + c11 * f.y + c21 * f.z) * inv,
                 (c02 * f.x + c12 * f.y + c22 * f.z) * inv);
    return frame.rotate_vector(wb - x);
}

void integrate_body(World& world, uint32_t slot, Real dt)
{
    const BodyConfig& body = world.body_config[slot];
    const BodyMass& mass = world.body_mass[slot];
    BodyMotion& m = world.body_motion[slot];
    m.pre_v = m.v;
    m.pre_w = m.w;

    Vec3 accel = m.accel;
    if (!(body.flags & AGES_PHYS_BODY_NO_GRAVITY)) accel += world.config.gravity;

    Real linear_mult = 1 - mass.linear_drag * dt;
    Real angular_mult = 1 - mass.angular_drag * dt;
    if (linear_mult < 0) linear_mult = 0;
    if (angular_mult < 0) angular_mult = 0;
    m.v += accel * dt;
    m.v += m.impulse_v;
    m.v *= linear_mult;
    m.w += m.ang_accel * dt;
    m.w += m.impulse_w;
    m.w *= angular_mult;
    m.impulse_v = m.impulse_w = Vec3();

    const Rotation3 com_rot = m.r * mass.rom;
    if (body.flags & AGES_PHYS_BODY_GYROSCOPIC) m.w = gyroscopic(m.w, com_rot, mass.inertia, dt);

    if (body.max_linear_speed > 0) {
        const Real sq = m.v.size_squared();
        if (sq > body.max_linear_speed * body.max_linear_speed) m.v *= body.max_linear_speed / dm::sqrt(sq);
    }
    Real max_w = kHackMaxAngularVelocity;
    if (body.max_angular_speed > 0 && body.max_angular_speed < max_w) max_w = body.max_angular_speed;
    const Real w_sq = m.w.size_squared();
    if (w_sq > max_w * max_w) m.w *= max_w / dm::sqrt(w_sq);

    const Vec3 com = m.x + m.r.rotate_vector(mass.com) + m.v * dt;
    const Rotation3 q_com = Rotation3::integrate_rotation_with_angular_velocity(com_rot, m.w, dt);
    m.q = (q_com * mass.rom.inverse()).get_normalized();
    m.p = com - m.q.rotate_vector(mass.com);
}

}  // namespace

Vec3 angular_velocity_between(const Rotation3& r0, const Rotation3& r1, Real dt)
{
    Rotation3 b = r1;
    if (r0.x * b.x + r0.y * b.y + r0.z * b.z + r0.w * b.w < 0) b = Rotation3(-b.x, -b.y, -b.z, -b.w);
    const Rotation3 delta = Rotation3(b.x - r0.x, b.y - r0.y, b.z - r0.z, b.w - r0.w) * r0.inverse();
    return Vec3(delta.x, delta.y, delta.z) * (Real(2) / dt);
}

void apply_kinematic_targets(World& world, Real dt, Real step_fraction)
{
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (world.body_config[slot].type != AGES_PHYS_BODY_KINEMATIC || world.is_disabled(slot)) continue;
        BodyMotion& m = world.body_motion[slot];
        BodyStatus& s = world.body_status[slot];
        const Vec3 old_x = m.x;
        const Rotation3 old_r = m.r;
        switch (s.kinematic_mode) {
        case kTargetReset:
            m.v = m.w = Vec3();
            s.kinematic_mode = kTargetNone;
            break;
        case kTargetPosition: {
            Vec3 x = m.target_x;
            Rotation3 r = m.target_r;
            if (step_fraction < 1) {
                x = m.x + (m.target_x - m.x) * step_fraction;
                r = slerp(m.r, m.target_r, step_fraction);
            } else {
                s.kinematic_mode = kTargetReset;
            }
            m.v = (x - m.x) / dt;
            m.w = angular_velocity_between(m.r, r, dt);
            m.x = x;
            m.r = r;
            break;
        }
        case kTargetVelocity:
            m.x += m.v * dt;
            m.r = Rotation3::integrate_rotation_with_angular_velocity(m.r, m.w, dt);
            break;
        default: break;
        }
        m.p = m.x;
        m.q = m.r;
        m.pre_v = m.v;
        m.pre_w = m.w;
        if (!same_vec(old_x, m.x) || !same_rot(old_r, m.r)) s.bits |= kBodyMoved;
    }
}

void integrate_bodies(World& world, Real dt)
{
    phys_parallel_for(world, world.bodies.size(), kBodyGrain, [&](uint32_t begin, uint32_t end, uint32_t) {
        for (uint32_t i = begin; i < end; ++i) {
            const uint32_t slot = world.bodies.index_at(i);
            if (world.is_awake(slot)) integrate_body(world, slot, dt);
        }
    });
}

void update_moving_bounds(World& world, Real dt)
{
    // The partition is not thread safe: this stays on the calling thread.
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (world.is_disabled(slot) ||
            !(world.is_awake(slot) || (world.body_config[slot].type == AGES_PHYS_BODY_KINEMATIC &&
                                       (world.body_status[slot].bits & kBodyMoved))))
            continue;
        body_update_bounds(world, slot, dt);
        body_sync_partition(world, slot);
    }
}

void update_positions(World& world)
{
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        if (!world.is_awake(slot)) continue;
        BodyMotion& m = world.body_motion[slot];
        if (!same_vec(m.x, m.p) || !same_rot(m.r, m.q)) world.body_status[slot].bits |= kBodyMoved;
        m.x = m.p;
        m.r = m.q;
    }
}

}  // namespace phys
}  // namespace ages
