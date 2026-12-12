// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Island/IslandGroup solve
//           (PBDRigidsEvolutionGBF.cpp, Evolution/SolverBodyContainer.cpp,
//           Collision/PBDCollisionContainerSolver.cpp), Private/Chaos/MassConditioning.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: every awake island is its own solver group. 5.9's initial-overlap
// preservation is off (its default initial depenetration velocity of 0 would keep
// spawned overlaps forever); overlaps are pushed out at the world's maximum
// depenetration speed (0 = at once). A group of many contacts is solved across
// all workers in waves of contacts that share no dynamic body, with bit-identical
// results (solve_group_wide).
#include <string.h>

#include "collision_state.hpp"
#include "contact_solver.hpp"
#include "joints_api.hpp"
#include "parallel.hpp"

namespace ages {
namespace phys {

// FSolverBodyContainer of one island: a slice of the step's body states.
struct SolverBodyContainer {
    SolverBodyState* states;
    uint32_t* slots;
    uint32_t count;
    uint32_t capacity;
    uint32_t group;          // island index + 1
    uint32_t* stamp;         // per body slot: group that holds it
    int32_t* index;          // per body slot: index in that group
};

int32_t solver_body_find_or_add(SolverBodyContainer& c, uint32_t body_slot)
{
    if (c.stamp[body_slot] == c.group) return c.index[body_slot];
    if (c.count >= c.capacity) return 0;   // the capacity is an upper bound
    c.stamp[body_slot] = c.group;
    c.index[body_slot] = int32_t(c.count);
    c.slots[c.count] = body_slot;
    return int32_t(c.count++);
}

SolverBodyState* solver_body_get(SolverBodyContainer& c, int32_t index) { return c.states + index; }

namespace {

constexpr SolverReal kMinInvMassScale = 0.77f;     // shock propagation
constexpr int32_t kPositionShockIterations = 3;
constexpr int32_t kVelocityShockIterations = 2;
constexpr int32_t kPositionFrictionIterations = 4;
constexpr int32_t kVelocityFrictionIterations = 1;
constexpr Real kMaxRotationRatio = 2.5;            // inertia conditioning
constexpr Real kRotationRatioExtent = 20;

// ---- collisions as a constraint container (id 0) --------------------------------

struct ContactContainer {
    World* world;
    const IslandConstraintRef* refs;
    ContactSolver* solvers;
    int32_t count;
};

void contacts_reset(void* self, int32_t) { static_cast<ContactContainer*>(self)->count = 0; }
int32_t contacts_num(const void* self) { return static_cast<const ContactContainer*>(self)->count; }
void contacts_add_constraints(void* self, const IslandConstraintRef* refs, int32_t count)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    c.refs = refs;
    c.count = count;
}
void contacts_add_bodies(void* self, SolverBodyContainer& bodies)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    const CollisionState& state = *c.world->collisions;
    for (int32_t i = 0; i < c.count; ++i) {
        const ConstraintHead& h = state.pool[c.refs[i].index].h;
        c.solvers[i].body_index[0] = solver_body_find_or_add(bodies, h.slot0);
        c.solvers[i].body_index[1] = solver_body_find_or_add(bodies, h.slot1);
        c.solvers[i].body[0].body = solver_body_get(bodies, c.solvers[i].body_index[0]);
        c.solvers[i].body[1].body = solver_body_get(bodies, c.solvers[i].body_index[1]);
    }
}

RigidTransform3 predicted_shape(const World& world, uint32_t slot, uint32_t shape)
{
    RigidTransform3 actor;
    actor.rotation = world.body_motion[slot].q;
    actor.translation = world.body_motion[slot].p;
    return world.body_config[slot].shapes[shape].local * actor;
}

SolverVec3 normalized(const SolverVec3& v, SolverReal tolerance, bool& ok)
{
    const SolverReal sq = v.size_squared();
    ok = sq > tolerance;
    return ok ? v * (1 / dm::sqrt(sq)) : v;
}

// UpdateCollisionSolverContactPointFromConstraint.
void gather_point(const World& world, const ManifoldPoint& mp, const ConstraintHead& h, const RigidTransform3& tm0,
                  const RigidTransform3& tm1, const ContactSolver& solver, ContactSolverPoint& out, Real dt)
{
    const SolverBodyState& b0 = *solver.body[0].body;
    const SolverBodyState& b1 = *solver.body[1].body;
    const Real weight0 = b0.inv_m, weight1 = b1.inv_m;
    const Vec3 c0 = tm0.transform_position_no_scale(Vec3(mp.contact.shape_contact_points[0]));
    const Vec3 c1 = tm1.transform_position_no_scale(Vec3(mp.contact.shape_contact_points[1]));
    const Vec3 contact = (c0 * weight0 + c1 * weight1) / (weight0 + weight1);
    const SolverVec3 r0 = SolverVec3(contact - b0.p);
    const SolverVec3 r1 = SolverVec3(contact - b1.p);
    const SolverVec3 n = SolverVec3(tm1.rotation.rotate_vector(Vec3(mp.contact.shape_contact_normal)));

    // Any vector not parallel to the normal gives a tangent basis; take host axes
    // so the basis is the same in every convention.
    bool ok = false;
    SolverVec3 u = normalized(SolverVec3::cross(SolverVec3(world.ctx->right), n), SolverReal(1.e-4), ok);
    if (!ok) u = normalized(SolverVec3::cross(SolverVec3(world.ctx->up), n), SolverReal(0), ok);

    const bool anchored = (mp.flags & kPointHasAnchor) != 0;
    const bool initial = (mp.flags & kPointInitialContact) != 0;
    SolverVec3 velocity(0, 0, 0);
    SolverReal velocity_n = 0;
    if (!anchored || h.restitution > 0 || initial) {
        velocity = (b0.v + SolverVec3::cross(b0.w, r0)) - (b1.v + SolverVec3::cross(b1.w, r1));
        velocity_n = SolverVec3::dot(velocity, n);
        const SolverVec3 tangential = velocity - n * velocity_n;
        const SolverVec3 along = normalized(tangential, SolverReal(1.e-4), ok);
        if (ok) u = along;
    }
    const SolverVec3 v = SolverVec3::cross(n, u);

    SolverVec3 friction;
    if (anchored)
        friction = SolverVec3(tm0.transform_position_no_scale(Vec3(mp.anchor[0])) -
                              tm1.transform_position_no_scale(Vec3(mp.anchor[1])));
    else
        friction = velocity * SolverReal(dt);

    const SolverVec3 delta = SolverVec3(c0 - c1);
    SolverReal delta_n = SolverVec3::dot(delta, n);
    out.delta_u = SolverVec3::dot(delta + friction, u);
    out.delta_v = SolverVec3::dot(delta + friction, v);

    out.target_velocity = 0;
    if (h.restitution > 0 && velocity_n < -h.restitution_threshold * SolverReal(dt))
        out.target_velocity = -h.restitution * velocity_n;

    if (world.config.max_depenetration_speed > 0) {
        const SolverReal max_push = SolverReal(world.config.max_depenetration_speed * dt);
        if (delta_n < -max_push) delta_n = -max_push;
    }
    out.delta_normal = delta_n - mp.target_phi;

    out.normal = n;
    out.tangent_u = u;
    out.tangent_v = v;
    out.rxn0 = SolverVec3::cross(r0, n);
    out.rxu0 = SolverVec3::cross(r0, u);
    out.rxv0 = SolverVec3::cross(r0, v);
    out.rxn1 = SolverVec3::cross(r1, n);
    out.rxu1 = SolverVec3::cross(r1, u);
    out.rxv1 = SolverVec3::cross(r1, v);
    out.push_normal = out.push_u = out.push_v = 0;
    out.impulse_normal = out.impulse_u = out.impulse_v = 0;
    out.friction_ratio = 0;
}

void contacts_gather(void* self, Real dt, int32_t begin, int32_t end)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    const World& world = *c.world;
    const CollisionState& state = *world.collisions;
    for (int32_t i = begin; i < end; ++i) {
        const Constraint& constraint = state.pool[c.refs[i].index];
        const ConstraintHead& h = constraint.h;
        ContactSolver& s = c.solvers[i];
        s.static_friction = h.friction_static;
        s.dynamic_friction = h.friction_dynamic;
        s.velocity_friction = h.friction_dynamic;
        s.min_friction_push_out = h.base_friction_impulse;
        for (int k = 0; k < 2; ++k) {
            s.body[k].inv_m_scale = s.body[k].inv_i_scale = s.body[k].shock_propagation_scale = 1;
        }
        s.num_points = 0;
        if (!s.dynamic(0) && !s.dynamic(1)) continue;
        const RigidTransform3 tm0 = predicted_shape(world, h.slot0, h.shape0);
        const RigidTransform3 tm1 = predicted_shape(world, h.slot1, h.shape1);
        for (uint32_t j = 0; j < h.num_points; ++j) {
            if (constraint.points[j].flags & kPointDisabled) continue;
            s.point_of[s.num_points] = uint8_t(j);
            gather_point(world, constraint.points[j], h, tm0, tm1, s, s.points[s.num_points], dt);
            ++s.num_points;
        }
        s.update_mass();
    }
}

void contacts_position(void* self, Real, int32_t it, int32_t num_its, int32_t begin, int32_t end)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    const bool friction = it >= num_its - kPositionFrictionIterations;
    const bool shock = it >= num_its - kPositionShockIterations;
    for (int32_t i = begin; i < end; ++i) {
        c.solvers[i].set_shock_propagation(shock ? kMinInvMassScale : 1);
        c.solvers[i].solve_position(friction);
    }
}

void contacts_velocity(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    const bool friction = it >= num_its - kVelocityFrictionIterations;
    const bool shock = it >= num_its - kVelocityShockIterations;
    for (int32_t i = begin; i < end; ++i) {
        c.solvers[i].set_shock_propagation(shock ? kMinInvMassScale : 1);
        c.solvers[i].solve_velocity(SolverReal(dt), friction);
    }
}

void contacts_projection(void*, Real, int32_t, int32_t, int32_t, int32_t) {}

// UpdateCollisionConstraintFromSolver + SetSolverResults.
void contacts_scatter(void* self, Real dt, int32_t begin, int32_t end)
{
    ContactContainer& c = *static_cast<ContactContainer*>(self);
    CollisionState& state = *c.world->collisions;
    const float inv_dt = float(Real(1) / dt);
    for (int32_t i = begin; i < end; ++i) {
        Constraint& constraint = state.pool[c.refs[i].index];
        ConstraintHead& h = constraint.h;
        const ContactSolver& s = c.solvers[i];
        if (state.substep == 0) h.normal_impulse = 0;
        h.num_saved = 0;
        uint32_t next = 0;
        for (uint32_t j = 0; j < h.num_points; ++j) {
            ManifoldPoint& mp = constraint.points[j];
            SolverVec3 total(0, 0, 0);
            SolverReal ratio = 0;
            if (next < s.num_points && s.point_of[next] == j) {
                const ContactSolverPoint& p = s.points[next++];
                const SolverVec3 push = p.normal * p.push_normal + p.tangent_u * p.push_u + p.tangent_v * p.push_v;
                const SolverVec3 impulse =
                    p.normal * p.impulse_normal + p.tangent_u * p.impulse_u + p.tangent_v * p.impulse_v;
                total = impulse + push * inv_dt;
                ratio = p.friction_ratio;
                h.normal_impulse += SolverVec3::dot(total, p.normal);
            }
            mp.impulse = Vec3f(total.x, total.y, total.z);
            mp.flags &= ~kPointInsideCone;

            // Remember where friction should hold this point next time.
            SavedPoint& saved = constraint.saved[h.num_saved];
            if (ratio >= SolverReal(1) - SolverReal(1.e-4)) {
                saved.points[0] = mp.anchor[0];
                saved.points[1] = mp.anchor[1];
                mp.flags |= kPointInsideCone;
            } else if (ratio < SolverReal(1.e-4)) {
                // A full manifold keeps no unloaded anchors: others will carry them.
                if (h.num_points >= kConstraintPoints) continue;
                saved.points[0] = mp.contact.shape_contact_points[0];
                saved.points[1] = mp.contact.shape_contact_points[1];
            } else {
                for (int k = 0; k < 2; ++k) {
                    const Vec3f a = mp.contact.shape_contact_points[k];
                    saved.points[k] = a + (mp.anchor[k] - a) * ratio;
                }
            }
            ++h.num_saved;
        }
    }
}

const ConstraintContainerOps kContactOps = {
    0, 0,
    contacts_reset, contacts_num, contacts_add_constraints, contacts_add_bodies,
    contacts_gather, contacts_scatter,
    nullptr, nullptr, nullptr,
    contacts_position, contacts_velocity, contacts_projection,
};

// ---- bodies ---------------------------------------------------------------------

// MassConditioning.cpp: reduce the inverse inertia of thin bodies.
Vec3 conditioning_scale(const World& world, uint32_t slot)
{
    const BodyMass& mass = world.body_mass[slot];
    const Vec3 one(1, 1, 1);
    const Rotation3 to_mass = mass.rom.inverse();
    AABB3 local = AABB3::empty_aabb();
    const AABB3& b = mass.local_bounds;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 p((corner & 1) ? b.max.x : b.min.x, (corner & 2) ? b.max.y : b.min.y,
                     (corner & 4) ? b.max.z : b.min.z);
        local.grow_to_include(to_mass.rotate_vector(p - mass.com));
    }
    Vec3 extents = local.extents() * Real(0.5);
    joints_conditioning_extents(*world.joints, slot, mass.com, mass.rom, extents);

    const Vec3& inv_i = mass.inv_i;
    Real min_inv = inv_i.x < inv_i.y ? inv_i.x : inv_i.y;
    if (inv_i.z < min_inv) min_inv = inv_i.z;                    // AGES-AXIS-OK: smallest principal value
    Real min_extent = extents.x < extents.y ? extents.x : extents.y;
    if (extents.z < min_extent) min_extent = extents.z;          // AGES-AXIS-OK: smallest extent
    if (!(mass.inv_m > Real(1.e-20) && min_inv > Real(1.e-4) && min_extent > Real(1.e-8))) return one;

    const Vec3 ratio = inv_i / mass.inv_m;
    const Real ex = extents.x * extents.x, ey = extents.y * extents.y, ez = extents.z * extents.z;
    const Vec3 from_x = Vec3(0, ratio.y, ratio.z) * ex;
    const Vec3 from_y = Vec3(ratio.x, 0, ratio.z) * ey;
    const Vec3 from_z = Vec3(ratio.x, ratio.y, 0) * ez;
    Real max_extent = extents.x > extents.y ? extents.x : extents.y;
    if (extents.z > max_extent) max_extent = extents.z;          // AGES-AXIS-OK: largest extent
    Real size = max_extent / kRotationRatioExtent;
    if (size > 1) size = 1;
    const Real target = size * kMaxRotationRatio;
    Vec3 scale = one;
    for (int axis = 0; axis < 3; ++axis) {
        Real r = from_x[axis] > from_y[axis] ? from_x[axis] : from_y[axis];
        if (from_z[axis] > r) r = from_z[axis];
        if (r > 0 && target / r < 1) scale[axis] = target / r;
    }
    return scale;
}

void update_world_inertia(SolverBodyState& s)
{
    // R diag(inv_i_local) R^T, R the world rotation of mass.
    const Vec3 columns[3] = {s.q.rotate_vector(Vec3(1, 0, 0)),    // AGES-AXIS-OK: mass-frame basis
                             s.q.rotate_vector(Vec3(0, 1, 0)),    // AGES-AXIS-OK: mass-frame basis
                             s.q.rotate_vector(Vec3(0, 0, 1))};   // AGES-AXIS-OK: mass-frame basis
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            s.inv_i.m[r][c] = float(columns[0][r] * columns[0][c]) * s.inv_i_local.x +
                              float(columns[1][r] * columns[1][c]) * s.inv_i_local.y +
                              float(columns[2][r] * columns[2][c]) * s.inv_i_local.z;
        }
    }
}

void gather_body(const World& world, uint32_t slot, SolverBodyState& s)
{
    memset(static_cast<void*>(&s), 0, sizeof(s));
    const BodyMotion& m = world.body_motion[slot];
    s.ro_m = Rotation3();
    s.level = world.body_step[slot].level;
    if (!world.is_awake(slot)) {
        s.x = m.x;
        s.r = m.r;
        s.p = m.p;
        s.q = m.q;
        if (world.body_config[slot].type == AGES_PHYS_BODY_KINEMATIC) {
            s.v = SolverVec3(m.v);
            s.w = SolverVec3(m.w);
        }
        return;
    }
    const BodyMass& mass = world.body_mass[slot];
    s.co_m = mass.com;
    s.ro_m = mass.rom;
    s.x = m.x + m.r.rotate_vector(mass.com);
    s.r = m.r * mass.rom;
    s.p = m.p + m.q.rotate_vector(mass.com);
    s.q = m.q * mass.rom;
    s.v = SolverVec3(m.v);
    s.w = SolverVec3(m.w);
    s.inv_m = SolverReal(mass.inv_m);
    Vec3 inv_i = mass.inv_i;
    if (world.body_config[slot].flags & AGES_PHYS_BODY_INERTIA_CONDITIONING)
        inv_i = inv_i * conditioning_scale(world, slot);
    s.inv_i_local = SolverVec3(inv_i);
    update_world_inertia(s);
}

void apply_corrections(SolverBodyState& s)
{
    if (!(s.inv_m > 0)) return;
    s.p += Vec3(s.dp) + Vec3(s.cp);
    const Vec3 rotation = Vec3(s.dq) + Vec3(s.cq);
    if (rotation.x != 0 || rotation.y != 0 || rotation.z != 0)
        s.q = Rotation3::integrate_rotation_with_angular_velocity(s.q, rotation, 1).get_normalized();
    s.dp = s.dq = s.cp = s.cq = SolverVec3(0, 0, 0);
}

void implicit_velocity(SolverBodyState& s, SolverReal inv_dt)
{
    if (!(s.inv_m > 0)) return;
    s.v += s.dp * inv_dt;
    s.w += s.dq * inv_dt;
}

void scatter_body(World& world, uint32_t slot, SolverBodyState& s)
{
    if (!(s.inv_m > 0)) return;
    apply_corrections(s);
    BodyMotion& m = world.body_motion[slot];
    m.q = (s.q * s.ro_m.inverse()).get_normalized();
    m.p = s.p - m.q.rotate_vector(s.co_m);
    m.v = Vec3(s.v);
    m.w = Vec3(s.w);
}

// ---- one island group ------------------------------------------------------------

struct Group {
    uint32_t island;
    SolverBodyContainer bodies;
    ContactContainer contacts;
    void* joints;            // Track C container solver, null without joints
    uint32_t wave_first;     // into CollisionState::wave_count, or kNoWaves
    uint32_t waves;
};
constexpr uint32_t kNoWaves = 0xFFFFFFFFu;

void solve_group(World& world, Group& group, Real dt)
{
    SolverBodyContainer& bodies = group.bodies;
    for (uint32_t i = 0; i < bodies.count; ++i) gather_body(world, bodies.slots[i], bodies.states[i]);

    const ConstraintContainerOps* ops[2] = {&kContactOps, group.joints ? joints_container_ops() : nullptr};
    void* self[2] = {&group.contacts, group.joints};
    int32_t count[2] = {0, 0};
    for (int k = 0; k < 2; ++k)
        if (ops[k]) count[k] = ops[k]->num_constraints(self[k]);

    for (int k = 0; k < 2; ++k)
        if (ops[k]) ops[k]->gather_input(self[k], dt, 0, count[k]);
    for (int k = 0; k < 2; ++k)
        if (ops[k] && ops[k]->pre_apply_position) ops[k]->pre_apply_position(self[k], dt, 0, count[k]);
    const int32_t position = world.config.position_iterations;
    for (int32_t it = 0; it < position; ++it)
        for (int k = 0; k < 2; ++k)
            if (ops[k]) ops[k]->apply_position(self[k], dt, it, position, 0, count[k]);

    const SolverReal inv_dt = SolverReal(Real(1) / dt);
    for (uint32_t i = 0; i < bodies.count; ++i) implicit_velocity(bodies.states[i], inv_dt);

    for (int k = 0; k < 2; ++k)
        if (ops[k] && ops[k]->pre_apply_velocity) ops[k]->pre_apply_velocity(self[k], dt, 0, count[k]);
    const int32_t velocity = world.config.velocity_iterations;
    for (int32_t it = 0; it < velocity; ++it)
        for (int k = 0; k < 2; ++k)
            if (ops[k]) ops[k]->apply_velocity(self[k], dt, it, velocity, 0, count[k]);

    for (uint32_t i = 0; i < bodies.count; ++i) apply_corrections(bodies.states[i]);
    for (int k = 0; k < 2; ++k)
        if (ops[k] && ops[k]->pre_apply_projection) ops[k]->pre_apply_projection(self[k], dt, 0, count[k]);
    const int32_t projection = world.config.projection_iterations;
    for (int32_t it = 0; it < projection; ++it)
        for (int k = 0; k < 2; ++k)
            if (ops[k]) ops[k]->apply_projection(self[k], dt, it, projection, 0, count[k]);

    for (int k = 0; k < 2; ++k)
        if (ops[k]) ops[k]->scatter_output(self[k], dt, 0, count[k]);
    for (uint32_t i = 0; i < bodies.count; ++i) scatter_body(world, bodies.slots[i], bodies.states[i]);
}

// ---- one big island group across workers (AGES) ---------------------------------
// The contacts of a group are solved Gauss-Seidel in island order, each one reading
// and writing only its own two bodies, and only the dynamic ones. Give each contact
// the wave 1 + the latest wave of its dynamic bodies, in island order: every body
// then sees its contacts in the same order as before, so each contact computes from
// the same body state and the results are bit-identical to the serial solve, for any
// worker count. The contacts of one wave share no dynamic body and run in parallel.
// One parallel_for runs the whole group: each lane walks the same list of phases,
// claiming chunks of the current phase, and a phase starts once every chunk of the
// one before is done. A lane only waits for chunks another lane has claimed and is
// running, so lanes the host runs one after another cannot deadlock.

constexpr int32_t kWaveMinContacts = 256;   // smaller groups solve whole on one worker
constexpr uint32_t kContactChunk = 16, kBodyChunk = 64;

// SolverBodyState::inv_m > 0 as gather_body will set it: asleep bodies get 0.
bool solver_dynamic(const World& world, uint32_t slot)
{
    return world.is_awake(slot) && SolverReal(world.body_mass[slot].inv_m) > 0;
}

// Reorders refs by wave (stable) and appends the wave offsets to state.wave_count.
bool wave_order(const World& world, CollisionState& state, IslandConstraintRef* refs, uint32_t n, Group& group)
{
    if (!state.wave_of.resize(n) || !state.wave_refs.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const ConstraintHead& h = state.pool[refs[i].index].h;
        state.wave_last[h.slot0] = state.wave_last[h.slot1] = 0;
    }
    uint32_t waves = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const ConstraintHead& h = state.pool[refs[i].index].h;
        const bool d0 = solver_dynamic(world, h.slot0), d1 = solver_dynamic(world, h.slot1);
        uint32_t w = 0;
        if (d0 && state.wave_last[h.slot0] > w) w = state.wave_last[h.slot0];
        if (d1 && state.wave_last[h.slot1] > w) w = state.wave_last[h.slot1];
        if (d0) state.wave_last[h.slot0] = w + 1;
        if (d1) state.wave_last[h.slot1] = w + 1;
        state.wave_of[i] = w;
        if (w + 1 > waves) waves = w + 1;
    }
    const uint32_t first = state.wave_count.size();
    if (!state.wave_count.resize(first + waves + 1)) return false;
    uint32_t* offset = state.wave_count.data() + first;
    memset(offset, 0, size_t(waves + 1) * sizeof(uint32_t));
    for (uint32_t i = 0; i < n; ++i) ++offset[state.wave_of[i] + 1];
    for (uint32_t w = 0; w < waves; ++w) offset[w + 1] += offset[w];
    for (uint32_t i = 0; i < n; ++i) state.wave_refs[offset[state.wave_of[i]]++] = refs[i];
    for (uint32_t w = waves; w > 0; --w) offset[w] = offset[w - 1];   // back to starts
    offset[0] = 0;
    memcpy(refs, state.wave_refs.data(), size_t(n) * sizeof(IslandConstraintRef));
    group.wave_first = first;
    group.waves = waves;
    return true;
}

enum PhaseKind : uint32_t {
    kPhaseGatherBodies, kPhaseGatherContacts, kPhaseContactPosition, kPhaseContactVelocity, kPhaseImplicit,
    kPhaseCorrect, kPhaseScatterContacts, kPhaseScatterBodies, kPhaseJoint,
};
enum JointCall : uint32_t {
    kJointGather, kJointPrePosition, kJointPosition, kJointPreVelocity, kJointVelocity, kJointPreProjection,
    kJointProjection, kJointScatter,
};

struct Phase {
    uint32_t kind, call, it, begin, end, chunk, chunks, _pad0;
};

struct PhaseList {
    Phase* phases;
    uint32_t count, capacity;
    void add(uint32_t kind, uint32_t call, uint32_t it, uint32_t begin, uint32_t end, uint32_t chunk)
    {
        Phase& p = phases[count++];
        p = {kind, call, it, begin, end, chunk, chunk ? (end - begin + chunk - 1) / chunk : 1, 0};
    }
};

inline void cpu_pause()
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

void run_phase(World& world, Group& group, const Phase& p, uint32_t begin, uint32_t end, Real dt)
{
    SolverBodyContainer& bodies = group.bodies;
    const ConstraintContainerOps* joints = joints_container_ops();
    const int32_t b = int32_t(begin), e = int32_t(end);
    switch (p.kind) {
    case kPhaseGatherBodies:
        for (uint32_t i = begin; i < end; ++i) gather_body(world, bodies.slots[i], bodies.states[i]);
        break;
    case kPhaseGatherContacts: kContactOps.gather_input(&group.contacts, dt, b, e); break;
    case kPhaseContactPosition:
        kContactOps.apply_position(&group.contacts, dt, int32_t(p.it), world.config.position_iterations, b, e);
        break;
    case kPhaseContactVelocity:
        kContactOps.apply_velocity(&group.contacts, dt, int32_t(p.it), world.config.velocity_iterations, b, e);
        break;
    case kPhaseImplicit: {
        const SolverReal inv_dt = SolverReal(Real(1) / dt);
        for (uint32_t i = begin; i < end; ++i) implicit_velocity(bodies.states[i], inv_dt);
        break;
    }
    case kPhaseCorrect:
        for (uint32_t i = begin; i < end; ++i) apply_corrections(bodies.states[i]);
        break;
    case kPhaseScatterContacts: kContactOps.scatter_output(&group.contacts, dt, b, e); break;
    case kPhaseScatterBodies:
        for (uint32_t i = begin; i < end; ++i) scatter_body(world, bodies.slots[i], bodies.states[i]);
        break;
    case kPhaseJoint: {
        void* self = group.joints;
        const int32_t n = joints->num_constraints(self);
        const int32_t it = int32_t(p.it);
        switch (p.call) {
        case kJointGather: joints->gather_input(self, dt, 0, n); break;
        case kJointPrePosition: joints->pre_apply_position(self, dt, 0, n); break;
        case kJointPosition: joints->apply_position(self, dt, it, world.config.position_iterations, 0, n); break;
        case kJointPreVelocity: joints->pre_apply_velocity(self, dt, 0, n); break;
        case kJointVelocity: joints->apply_velocity(self, dt, it, world.config.velocity_iterations, 0, n); break;
        case kJointPreProjection: joints->pre_apply_projection(self, dt, 0, n); break;
        case kJointProjection: joints->apply_projection(self, dt, it, world.config.projection_iterations, 0, n); break;
        case kJointScatter: joints->scatter_output(self, dt, 0, n); break;
        }
        break;
    }
    }
}

// The steps of solve_group, in its order, as phases.
uint32_t build_phases(const World& world, const CollisionState& state, const Group& group, PhaseList& list)
{
    const uint32_t bodies = group.bodies.count, contacts = uint32_t(group.contacts.count);
    const uint32_t* wave = state.wave_count.data() + group.wave_first;
    const ConstraintContainerOps* joints = group.joints ? joints_container_ops() : nullptr;
    list.add(kPhaseGatherBodies, 0, 0, 0, bodies, kBodyChunk);
    list.add(kPhaseGatherContacts, 0, 0, 0, contacts, kContactChunk);
    if (joints) list.add(kPhaseJoint, kJointGather, 0, 0, 0, 0);
    if (joints && joints->pre_apply_position) list.add(kPhaseJoint, kJointPrePosition, 0, 0, 0, 0);
    for (int32_t it = 0; it < world.config.position_iterations; ++it) {
        for (uint32_t w = 0; w < group.waves; ++w) list.add(kPhaseContactPosition, 0, uint32_t(it), wave[w], wave[w + 1], kContactChunk);
        if (joints) list.add(kPhaseJoint, kJointPosition, uint32_t(it), 0, 0, 0);
    }
    list.add(kPhaseImplicit, 0, 0, 0, bodies, kBodyChunk);
    if (joints && joints->pre_apply_velocity) list.add(kPhaseJoint, kJointPreVelocity, 0, 0, 0, 0);
    for (int32_t it = 0; it < world.config.velocity_iterations; ++it) {
        for (uint32_t w = 0; w < group.waves; ++w) list.add(kPhaseContactVelocity, 0, uint32_t(it), wave[w], wave[w + 1], kContactChunk);
        if (joints) list.add(kPhaseJoint, kJointVelocity, uint32_t(it), 0, 0, 0);
    }
    list.add(kPhaseCorrect, 0, 0, 0, bodies, kBodyChunk);
    if (joints && joints->pre_apply_projection) list.add(kPhaseJoint, kJointPreProjection, 0, 0, 0, 0);
    // contacts_projection does nothing, so projection iterations are joints only
    for (int32_t it = 0; it < world.config.projection_iterations; ++it)
        if (joints) list.add(kPhaseJoint, kJointProjection, uint32_t(it), 0, 0, 0);
    list.add(kPhaseScatterContacts, 0, 0, 0, contacts, kContactChunk);
    if (joints) list.add(kPhaseJoint, kJointScatter, 0, 0, 0, 0);
    list.add(kPhaseScatterBodies, 0, 0, 0, bodies, kBodyChunk);
    return list.count;
}

uint32_t phase_bound(const World& world, const Group& group)
{
    const uint32_t its = uint32_t(world.config.position_iterations + world.config.velocity_iterations);
    return 11 + its * (group.waves + 1) + uint32_t(world.config.projection_iterations);   // 11 phases outside iterations
}

ages_result solve_group_wide(World& world, Group& group, Real dt)
{
    CollisionState& state = *world.collisions;
    const uint32_t bound = phase_bound(world, group);
    const uint32_t words = uint32_t(sizeof(Phase) / sizeof(uint32_t));
    if (!state.phase_words.resize(bound * (words + 2))) return AGES_ERR_OUT_OF_MEMORY;
    PhaseList list = {reinterpret_cast<Phase*>(state.phase_words.data()), 0, bound};
    const uint32_t count = build_phases(world, state, group, list);
    uint32_t* claim = state.phase_words.data() + bound * words;
    uint32_t* done = claim + bound;
    memset(claim, 0, size_t(2 * bound) * sizeof(uint32_t));
    const Phase* phases = list.phases;

    phys_parallel_for(world, phys_worker_count(world), 1, [&](uint32_t lane_begin, uint32_t lane_end, uint32_t) {
        for (uint32_t lane = lane_begin; lane < lane_end; ++lane) {
            for (uint32_t k = 0; k < count; ++k) {
                if (k > 0)
                    while (__atomic_load_n(&done[k - 1], __ATOMIC_ACQUIRE) != phases[k - 1].chunks) cpu_pause();
                const Phase& p = phases[k];
                for (;;) {
                    const uint32_t c = __atomic_fetch_add(&claim[k], 1u, __ATOMIC_RELAXED);
                    if (c >= p.chunks) break;
                    uint32_t begin = p.begin, end = p.end;
                    if (p.chunk) {
                        begin = p.begin + c * p.chunk;
                        end = begin + p.chunk < p.end ? begin + p.chunk : p.end;
                    }
                    run_phase(world, group, p, begin, end, dt);
                    __atomic_fetch_add(&done[k], 1u, __ATOMIC_RELEASE);
                }
            }
        }
    });
    return AGES_OK;
}

}  // namespace

ages_result solve_islands(World& world, Real dt)
{
    CollisionState& state = *world.collisions;
    const Host host = world.ctx->host;

    uint32_t groups = 0, body_bound = 0;
    for (const Island& island : state.islands) {
        if (!island.awake) continue;
        ++groups;
        body_bound += island.body_count + 2 * island.constraint_count + 2 * island.joint_count;
    }
    if (!groups) return AGES_OK;

    Array<Group> list(host, AGES_MEM_TEMP);
    if (!list.resize(groups) || !state.solver_states.resize(body_bound) || !state.solver_slots.resize(body_bound) ||
        !state.solver_stamp.resize(world.slot_count()) || !state.solver_index.resize(world.slot_count()) ||
        !state.contact_solvers.resize(state.island_constraints.size() * uint32_t(sizeof(ContactSolver))))
        return AGES_ERR_OUT_OF_MEMORY;
    memset(state.solver_stamp.data(), 0, size_t(state.solver_stamp.size()) * sizeof(uint32_t));
    ContactSolver* solvers = reinterpret_cast<ContactSolver*>(state.contact_solvers.data());
    // Big groups fan out across workers when there are any (same results either way).
    const bool wide = phys_worker_count(world) > 1;
    state.wave_count.clear();
    if (wide && !state.wave_last.resize(world.slot_count())) return AGES_ERR_OUT_OF_MEMORY;

    // Containers are filled on this thread; the iterations fan out.
    ages_result result = AGES_OK;
    uint32_t g = 0, body_at = 0;
    for (uint32_t i = 0; i < state.islands.size(); ++i) {
        const Island& island = state.islands[i];
        if (!island.awake) continue;
        Group& group = list[g++];
        group.island = i;
        const uint32_t capacity = island.body_count + 2 * island.constraint_count + 2 * island.joint_count;
        group.bodies = {state.solver_states.data() + body_at, state.solver_slots.data() + body_at, 0, capacity, g,
                        state.solver_stamp.data(), state.solver_index.data()};
        body_at += capacity;
        for (uint32_t b = 0; b < island.body_count; ++b)
            solver_body_find_or_add(group.bodies, state.island_bodies[island.body_begin + b]);

        group.wave_first = kNoWaves;
        group.waves = 0;
        IslandConstraintRef* refs = state.island_constraints.data() + island.constraint_begin;
        if (wide && int32_t(island.constraint_count) >= kWaveMinContacts &&
            !wave_order(world, state, refs, island.constraint_count, group)) {
            result = AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        group.contacts = {&world, nullptr, solvers + island.constraint_begin, 0};
        contacts_add_constraints(&group.contacts, refs, int32_t(island.constraint_count));
        contacts_add_bodies(&group.contacts, group.bodies);

        if (island.joint_count) {
            group.joints = joints_solver_new(*world.joints, world);
            if (!group.joints) {
                result = AGES_ERR_OUT_OF_MEMORY;
                break;
            }
            const ConstraintContainerOps* ops = joints_container_ops();
            ops->reset(group.joints, int32_t(island.joint_count));
            ops->add_constraints(group.joints, state.island_joints.data() + island.joint_begin,
                                 int32_t(island.joint_count));
            ops->add_bodies(group.joints, group.bodies);
        }
    }

    if (result == AGES_OK) {
        // Small groups one per worker, then each big group across all of them.
        phys_parallel_for(world, groups, 1, [&](uint32_t begin, uint32_t end, uint32_t) {
            for (uint32_t k = begin; k < end; ++k)
                if (list[k].wave_first == kNoWaves) solve_group(world, list[k], dt);
        });
        for (uint32_t k = 0; k < groups && result == AGES_OK; ++k)
            if (list[k].wave_first != kNoWaves) result = solve_group_wide(world, list[k], dt);
    }
    for (uint32_t k = 0; k < groups; ++k)
        if (list[k].joints) joints_solver_delete(list[k].joints);
    return result;
}

}  // namespace phys
}  // namespace ages
