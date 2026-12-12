// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Joint/PBDJointContainerSolver.cpp,
//           Private/Chaos/PBDJointConstraints.cpp (solver settings, SetSolverResults, ApplyPlasticityLimits)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The joint constraint container solver for one island group, behind
// ConstraintContainerOps. Only the cached (linear) solver is here. A world or
// static parent is solved against a local immovable body at the origin. As in 5.9
// the solver sees the joint reversed: its body 0 is the parent, body 1 the child.
// 5.9's cached solver reports no violation; the violation test here measures the
// error of the joint frames after the solve.

#include "src/joints_api.hpp"

#include <new>
#include <string.h>

#include "cached_solver.hpp"
#include "joint_utilities.hpp"
#include "src/world.hpp"

namespace ages {
namespace phys {

namespace {

using joint::CachedJointSolver;
using joint::kFloatMax;

struct Entry {
    uint32_t joint;         // container index (joint slot)
    int32_t child;          // solver body index
    int32_t parent;         // solver body index, -1 = the local immovable body
};

struct ContainerSolver {
    Host host;
    JointSet* set;
    World* world;
    SolverBodyContainer* bodies;
    JointSolverSettings settings;
    SolverBodyState immovable;
    CachedJointSolver* solvers;
    Entry* entries;
    uint32_t count;
    uint32_t capacity;
};

// FPBDJointSolverSettings::FPBDJointSolverSettings
JointSolverSettings default_settings()
{
    JointSolverSettings s = {};
    s.swing_twist_angle_tolerance = Real(1.0e-6f);
    s.position_tolerance = 0;
    s.angle_tolerance = 0;
    s.min_parent_mass_ratio = 0;
    s.max_inertia_ratio = 0;
    s.min_solver_stiffness = 1;
    s.max_solver_stiffness = 1;
    s.num_iterations_at_max_solver_stiffness = 1;
    s.num_shock_propagation_iterations = 0;
    s.use_simd = false;
    s.sort_enabled = false;
    s.solve_position_last = true;
    s.use_position_based_drives = true;
    s.enable_twist_limits = true;
    s.enable_swing_limits = true;
    s.enable_drives = true;
    return s;
}

ContainerSolver& as_solver(void* self) { return *static_cast<ContainerSolver*>(self); }
Joint& joint_of(ContainerSolver& c, uint32_t i) { return c.set->joints[c.entries[i].joint]; }
int32_t range_begin(int32_t begin) { return begin > 0 ? begin : 0; }
int32_t range_end(const ContainerSolver& c, int32_t end)
{
    return end < int32_t(c.count) ? end : int32_t(c.count);
}

void reset(void* self, int32_t max_constraints)
{
    ContainerSolver& c = as_solver(self);
    c.count = 0;
    c.bodies = nullptr;
    const uint32_t wanted = max_constraints > 0 ? uint32_t(max_constraints) : 0;
    if (wanted <= c.capacity) return;
    c.host.free(c.solvers);
    c.host.free(c.entries);
    c.capacity = 0;
    c.solvers = static_cast<CachedJointSolver*>(
        c.host.alloc_bytes(uint64_t(wanted) * sizeof(CachedJointSolver), alignof(CachedJointSolver), AGES_MEM_STATE));
    c.entries = c.host.alloc<Entry>(wanted, AGES_MEM_STATE);
    if (c.solvers && c.entries) c.capacity = wanted;
}

int32_t num_constraints(const void* self) { return int32_t(static_cast<const ContainerSolver*>(self)->count); }

void add_constraints(void* self, const IslandConstraintRef* constraints, int32_t count)
{
    ContainerSolver& c = as_solver(self);
    const World& world = *c.world;
    for (int32_t i = 0; i < count && c.count < c.capacity; ++i) {
        JointEdge edge;
        if (!joints_edge(*c.set, constraints[i].index, edge) || !edge.enabled) continue;
        // Only add a constraint if it is working on at least one dynamic body
        if (!world.is_dynamic(edge.body_slot0) &&
            (edge.body_slot1 == kJointNoBody || !world.is_dynamic(edge.body_slot1))) {
            continue;
        }
        new (&c.solvers[c.count]) CachedJointSolver();
        c.entries[c.count] = Entry{constraints[i].index, -1, -1};
        ++c.count;
    }
}

void add_bodies(void* self, SolverBodyContainer& bodies)
{
    ContainerSolver& c = as_solver(self);
    c.bodies = &bodies;
    for (uint32_t i = 0; i < c.count; ++i) {
        JointEdge edge;
        joints_edge(*c.set, c.entries[i].joint, edge);
        c.entries[i].child = solver_body_find_or_add(bodies, edge.body_slot0);
        const bool moves = edge.body_slot1 != kJointNoBody &&
                           c.world->body_config[edge.body_slot1].type != AGES_PHYS_BODY_STATIC;
        c.entries[i].parent = moves ? solver_body_find_or_add(bodies, edge.body_slot1) : -1;
    }
}

// A connector frame relative to the body's centre of mass.
RigidTransform3 com_relative(const SolverBodyState& body, const RigidTransform3& frame)
{
    const Rotation3 inverse_rom = body.ro_m.inverse();
    RigidTransform3 out;
    out.translation = inverse_rom.rotate_vector(frame.translation - body.co_m);
    out.rotation = inverse_rom * frame.rotation;
    return out;
}

void gather_input(void* self, Real dt, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        const Entry& e = c.entries[i];
        const Joint& j = joint_of(c, uint32_t(i));
        SolverBodyState* child = solver_body_get(*c.bodies, e.child);
        SolverBodyState* parent = e.parent >= 0 ? solver_body_get(*c.bodies, e.parent) : &c.immovable;
        RigidTransform3 parent_frame = j.settings.connector_transforms[1];
        if (e.parent < 0 && j.body1) parent_frame = parent_frame * c.world->actor_transform(HandlePool::index(j.body1));
        c.solvers[i].SetSolverBodies(parent, child);
        c.solvers[i].Init(dt, c.settings, j.settings, com_relative(*parent, parent_frame),
                          com_relative(*child, j.settings.connector_transforms[0]));
    }
}

// GetJointIterationStiffness
Real iteration_stiffness(const JointSolverSettings& settings, int32_t it, int32_t num_its)
{
    // Linearly interpolate betwwen MinStiffness and MaxStiffness over the first few iterations,
    // then clamp at MaxStiffness for the final NumIterationsAtMaxStiffness
    Real stiffness = settings.max_solver_stiffness;
    if (num_its > settings.num_iterations_at_max_solver_stiffness) {
        const Real t = joint::clamp_r(Real(it) / Real(num_its - settings.num_iterations_at_max_solver_stiffness),
                                      0, 1);
        stiffness = settings.min_solver_stiffness +
                    t * (settings.max_solver_stiffness - settings.min_solver_stiffness);
    }
    return joint::clamp_r(stiffness, 0, 1);
}

// GetJointShockPropagationInvMassScale
Real shock_scale(CachedJointSolver& solver, const JointSolverSettings& settings, const JointSettings& joint_settings,
                 int32_t it, int32_t num_its)
{
    if (joint_settings.shock_propagation_enabled && (it >= (num_its - settings.num_shock_propagation_iterations))) {
        if (solver.Body0().is_dynamic() && solver.Body1().is_dynamic()) {
            return joint::GetShockPropagationInvMassScale(settings, joint_settings);
        }
    }
    return Real(1);
}

// GetJointShouldBreak. The impulses are positional (mass x distance), so the force
// limit is converted to what it moves in one step.
bool should_break(const JointSettings& s, Real dt, const Vec3& linear, const Vec3& angular)
{
    const Real dt4 = dt * dt * dt * dt;
    if (s.linear_break_force != kFloatMax) {
        if (joint::size_sq(linear) / dt4 > s.linear_break_force * s.linear_break_force) return true;
    }
    if (s.angular_break_torque != kFloatMax) {
        if (joint::size_sq(angular) / dt4 > s.angular_break_torque * s.angular_break_torque) return true;
    }
    return false;
}

void apply_position(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    const Real stiffness = iteration_stiffness(c.settings, it, num_its);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        CachedJointSolver& solver = c.solvers[i];
        if (!solver.RequiresSolve()) continue;
        const JointSettings& s = joint_of(c, uint32_t(i)).settings;
        solver.Update(dt, c.settings, s);
        // Set parent inverse mass scale based on current shock propagation state
        solver.SetShockPropagationScales(shock_scale(solver, c.settings, s, it, num_its), Real(1), dt);
        solver.ApplyConstraints(dt, stiffness, c.settings, s);
        if (should_break(s, dt, solver.GetNetLinearImpulse(), solver.GetNetAngularImpulse())) {
            solver.SetIsBroken(true);
        }
    }
}

void apply_velocity(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    const Real stiffness = iteration_stiffness(c.settings, it, num_its);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        CachedJointSolver& solver = c.solvers[i];
        if (!solver.RequiresSolve()) continue;
        const JointSettings& s = joint_of(c, uint32_t(i)).settings;
        solver.Update(dt, c.settings, s);
        solver.SetShockPropagationScales(shock_scale(solver, c.settings, s, it, num_its), Real(1), dt);
        solver.ApplyVelocityConstraints(dt, stiffness, c.settings, s);
    }
}

// Projection reads the corrected positions again and treats dp/dq as its own motion
// only, so the solve's corrections are moved into p/q first. This leaves every
// corrected position where it was, and does nothing if the solver already did it.
void apply_corrections(joint::SolverBodyRef& body)
{
    SolverBodyState& state = body.state();
    state.p = body.corrected_p();
    state.q = body.corrected_q();
    state.dp = SolverVec3(Vec3());
    state.dq = SolverVec3(Vec3());
}

// Collect all the data for projection before any joint projects, so that the initial
// state of one joint is not polluted by an earlier projection.
// ADAPT: the reported impulses are taken here. InitProjection keeps the accumulated
// lambdas but rebuilds the constraint axes, whose signs follow the error, so the
// net impulse read after projection (as 5.9 does) can point the wrong way.
void pre_apply_projection(void* self, Real dt, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        CachedJointSolver& solver = c.solvers[i];
        Joint& j = joint_of(c, uint32_t(i));
        const JointSettings& s = j.settings;
        // NOTE: Particle order was reversed in the solver; the impulses are positional.
        const Real scale = dt > kSmallNumber ? Real(-1) / dt : Real(0);
        j.linear_impulse = joint::operator*(scale, solver.GetNetLinearImpulse());
        j.angular_impulse = joint::operator*(scale, solver.GetNetAngularImpulse());
        if (!solver.RequiresSolve() || !s.projection_enabled) continue;
        apply_corrections(solver.Body0());
        apply_corrections(solver.Body1());
        solver.InitProjection(dt, c.settings, s);
    }
}

void apply_projection(void* self, Real dt, int32_t it, int32_t num_its, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        CachedJointSolver& solver = c.solvers[i];
        const JointSettings& s = joint_of(c, uint32_t(i)).settings;
        if (!solver.RequiresSolve() || !s.projection_enabled) continue;
        if (it == 0) solver.ApplyTeleports(dt, c.settings, s);
        solver.ApplyProjections(dt, c.settings, s, it == (num_its - 1));
    }
}

RigidTransform3 actor_of(const joint::SolverBodyRef& body)
{
    const SolverBodyState& state = body.state();
    RigidTransform3 out;
    out.rotation = body.corrected_q() * state.ro_m.inverse();
    out.translation = body.corrected_p() - out.rotation.rotate_vector(state.co_m);
    return out;
}

// World joint frames of the solved joint: [0] parent, [1] child.
void solved_frames(const ContainerSolver& c, uint32_t i, const CachedJointSolver& solver, const Joint& j,
                   RigidTransform3 out[2])
{
    out[0] = j.settings.connector_transforms[1];
    if (c.entries[i].parent >= 0) {
        out[0] = out[0] * actor_of(solver.Body0());
    } else if (j.body1) {
        out[0] = out[0] * c.world->actor_transform(HandlePool::index(j.body1));
    }
    out[1] = j.settings.connector_transforms[0] * actor_of(solver.Body1());
    joint::shortest_arc(out[1].rotation, out[0].rotation);
}

bool is_violating(const JointSettings& s, const RigidTransform3 frames[2])
{
    if (s.linear_violation_callback_threshold != kFloatMax) {
        const Vec3 d = frames[0].inverse_transform_position_no_scale(frames[1].translation);
        Real sq = 0;
        for (int axis = 0; axis < 3; ++axis) {
            if (s.linear_motion_types[axis] == JointMotionType::Free) continue;
            const Real limit = s.linear_motion_types[axis] == JointMotionType::Limited ? s.linear_limit : 0;
            const Real excess = joint::abs_r(d[axis]) - limit;
            if (excess > 0) sq += excess * excess;
        }
        if (sq > s.linear_violation_callback_threshold * s.linear_violation_callback_threshold) return true;
    }
    if (s.angular_violation_callback_threshold != kFloatMax) {
        Real angles[3] = {0, 0, 0};
        joint::GetSwingTwistAngles(frames[0].rotation, frames[1].rotation,
                                   angles[int(JointAngularConstraintIndex::Twist)],
                                   angles[int(JointAngularConstraintIndex::Swing1)],
                                   angles[int(JointAngularConstraintIndex::Swing2)]);
        for (int axis = 0; axis < 3; ++axis) {
            if (s.angular_motion_types[axis] == JointMotionType::Free) continue;
            const Real limit = s.angular_motion_types[axis] == JointMotionType::Limited ? s.angular_limits[axis] : 0;
            const Real degrees = (joint::abs_r(angles[axis]) - limit) * Real(57.29577951308232);
            if (degrees > s.angular_violation_callback_threshold) return true;
        }
    }
    return false;
}

// ApplyPlasticityLimits: a drive target follows a joint pushed past its limit.
void apply_plasticity(const JointSolverSettings& solver_settings, JointSettings& s, const RigidTransform3 frames[2],
                      const Vec3& child_com)
{
    const bool has_linear = s.linear_plasticity_limit != kFloatMax;
    const bool has_angular = s.angular_plasticity_limit != kFloatMax;
    if ((!has_linear && !has_angular) || !solver_settings.enable_drives) return;

    if (has_linear && s.linear_plasticity_initial_distance_squared == kFloatMax) {
        // The distance of one moment arm of the joint: pivot to child, else pivot to parent.
        s.linear_plasticity_initial_distance_squared = joint::size_sq(s.connector_transforms[0].translation);
        if (joint::abs_r(s.linear_plasticity_initial_distance_squared) <= kSmallNumber) {
            s.linear_plasticity_initial_distance_squared = joint::size_sq(s.connector_transforms[1].translation);
        }
    }

    if (has_linear) {
        Vec3 displacement = frames[0].inverse_transform_position_no_scale(frames[1].translation);
        for (int axis = 0; axis < 3; ++axis) {
            if (!s.linear_position_drive_enabled[axis] || s.linear_motion_types[axis] == JointMotionType::Locked) {
                displacement[axis] = 0;
            }
        }
        const Real threshold = s.linear_plasticity_limit * s.linear_plasticity_limit *
                               s.linear_plasticity_initial_distance_squared;
        if (joint::size_sq(displacement - s.linear_drive_position_target) > threshold) {
            if (s.linear_plasticity_type == PlasticityType::Free) {
                s.linear_drive_position_target = displacement;
            } else {
                // Shrink and Grow are based on the distance between the joint pivot and the child.
                const Vec3 start =
                    s.connector_transforms[0].inverse_transform_position_no_scale(s.linear_drive_position_target);
                const Vec3 current = frames[0].inverse_transform_position_no_scale(child_com);
                const bool shrink = s.linear_plasticity_type == PlasticityType::Shrink &&
                                    joint::size_sq(current) < joint::size_sq(start);
                const bool grow = s.linear_plasticity_type == PlasticityType::Grow &&
                                  joint::size_sq(current) > joint::size_sq(start);
                if (shrink || grow) s.linear_drive_position_target = displacement;
            }
        }
    }
    if (has_angular) {
        constexpr int Twist = int(JointAngularConstraintIndex::Twist);
        constexpr int Swing1 = int(JointAngularConstraintIndex::Swing1);
        constexpr int Swing2 = int(JointAngularConstraintIndex::Swing2);
        Rotation3 swing, twist;
        joint::DecomposeSwingTwistLocal(frames[0].rotation, frames[1].rotation, swing, twist);
        if ((!s.angular_slerp_position_drive_enabled && !s.angular_twist_position_drive_enabled) ||
            s.angular_motion_types[Twist] == JointMotionType::Locked) {
            twist = Rotation3(0, 0, 0, 1);
        }
        if ((!s.angular_slerp_position_drive_enabled && !s.angular_swing_position_drive_enabled) ||
            (s.angular_motion_types[Swing1] == JointMotionType::Locked &&
             s.angular_motion_types[Swing2] == JointMotionType::Locked)) {
            swing = Rotation3(0, 0, 0, 1);
        }
        const Rotation3 displacement = swing * twist;
        const Rotation3& target = s.angular_drive_position_target;
        const Real d = target.x * displacement.x + target.y * displacement.y + target.z * displacement.z +
                       target.w * displacement.w;
        if (joint::acos_r(joint::clamp_r(2 * d * d - 1, -1, 1)) > s.angular_plasticity_limit) {
            s.angular_drive_position_target = displacement;
        }
    }
}

void scatter_output(void* self, Real dt, int32_t begin, int32_t end)
{
    ContainerSolver& c = as_solver(self);
    for (int32_t i = range_begin(begin); i < range_end(c, end); ++i) {
        CachedJointSolver& solver = c.solvers[i];
        Joint& j = joint_of(c, uint32_t(i));
        if (!(dt > kSmallNumber)) continue;
        if (solver.IsBroken()) j.flags |= kJointDisabled | kJointBroken | kJointBreakPending;

        RigidTransform3 frames[2];
        solved_frames(c, uint32_t(i), solver, j, frames);
        if (!solver.IsBroken() && is_violating(j.settings, frames)) j.flags |= kJointViolatePending;
        apply_plasticity(c.settings, j.settings, frames, solver.Body1().corrected_p());
        solver.Deinit();
    }
}

const ConstraintContainerOps kOps = {
    1, 0, reset, num_constraints, add_constraints, add_bodies, gather_input, scatter_output,
    nullptr, nullptr, pre_apply_projection, apply_position, apply_velocity, apply_projection,
};

}  // namespace

const ConstraintContainerOps* joints_container_ops() { return &kOps; }

void* joints_solver_new(JointSet& set, World& world)
{
    ContainerSolver* c = set.host.create<ContainerSolver>();
    if (!c) return nullptr;
    memset(static_cast<void*>(c), 0, sizeof(*c));
    c->host = set.host;
    c->set = &set;
    c->world = &world;
    c->settings = default_settings();
    c->immovable.ro_m = Rotation3(0, 0, 0, 1);
    c->immovable.r = Rotation3(0, 0, 0, 1);
    c->immovable.q = Rotation3(0, 0, 0, 1);
    return c;
}

void joints_solver_delete(void* solver)
{
    if (!solver) return;
    ContainerSolver* c = static_cast<ContainerSolver*>(solver);
    const Host host = c->host;
    host.free(c->solvers);
    host.free(c->entries);
    host.destroy(c);
}

}  // namespace phys
}  // namespace ages
