// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp, SoftsExternalForces.cpp;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothingSimulationSolver.cpp (Update, SetReferenceVelocityScale, ApplyPreSimulationTransforms),
//   ChaosClothingSimulationCloth.cpp (Update)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// One step of one instance, in the rule order of solver.hpp. AGES changes: one
// instance is the whole evolution; nothing here allocates; the runtime_* hooks
// (src/runtime.hpp: runtime pins and tearing) run after each iteration, substep and step.

#include "ages/cloth/solver.hpp"
#include "epic/solver/frame_rules.hpp"

#include "colliders_api.hpp"
#include "epic/mesh/normals.hpp"
#include "epic/solver/instance.hpp"
#include "runtime.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint32_t kSkinGrain = 256;
constexpr Real kSmoothingAlpha = 0.1f;

Real clampr(Real v, Real lo, Real hi) { return v < lo ? lo : (v > hi ? hi : v); }
int32_t round_clamped(Real v, int32_t lo, int32_t hi)
{
    if (!(v < Real(hi))) return hi;
    const int32_t r = int32_t(v + Real(0.5));
    return r < lo ? lo : r;
}

// Skins the animated sim mesh into solver space (positions and normals).
void skin(Instance& inst, const StepInput& in, const RigidTransform3& to_solver, const Parallel& par)
{
    const LodView& lod = *inst.lod;
    Vec3* positions = inst.animation_positions.data();
    Vec3* normals = inst.animation_normals.data();
    if (!inst.asset || !inst.bone_map) {
        for (int32_t i = 0; i < lod.particle_count; ++i) {
            positions[i] = to_solver.transform_position(lod.positions[i]);
            normals[i] = to_solver.transform_vector_no_scale(lod.normals[i]);
        }
        return;
    }
    const int32_t bones = int32_t(inst.skin.size());
    for (int32_t i = 0; i < bones; ++i) {
        const uint32_t b = inst.bone_map[i];
        const RigidTransform3 bone = b < uint32_t(in.bone_count) ? in.bone_transforms[b] : RigidTransform3::identity();
        inst.skin[uint32_t(i)] = make_skin_matrix(inst.asset->inverse_bind_poses[i], bone, to_solver);
    }
    struct Ctx { Instance* inst; Vec3* positions; Vec3* normals; } ctx = {&inst, positions, normals};
    parallel_chunks(par, uint32_t(lod.particle_count), kSkinGrain,
                    [](void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t) {
                        const Ctx& c = *static_cast<const Ctx*>(user);
                        const LodView& l = *c.inst->lod;
                        skin_sim_mesh(l.positions, l.normals, l.influences, c.inst->skin.data(),
                                      int32_t(c.inst->skin.size()), int32_t(begin), int32_t(end), c.positions, c.normals);
                    }, &ctx);
}

// 5.9 SetReferenceVelocityScale: how much of the reference space's motion the
// particles feel as inertia, and the transform that carries them with the rest.
struct ReferenceMotion {
    RigidTransform3 pre_simulation;    // solver space
    Vec3 fictitious_angular_velocity;  // world, rad/s
    Vec3 reference_location;           // solver space
};

ReferenceMotion reference_motion(Instance& inst, const RigidTransform3& old_ref, const RigidTransform3& new_ref,
                                 const Vec3& old_origin, const Vec3& new_origin, const Rotation3& component_rotation,
                                 Real inv_scale, Real dt, Real velocity_scale, bool teleported)
{
    const ages_cloth_config& c = *inst.config;
    RigidTransform3 old_local = old_ref;
    old_local.translation = (old_local.translation - old_origin) * inv_scale;
    const Rotation3 old_inverse = old_ref.rotation.inverse();
    const Vec3 world_delta = new_ref.translation - old_ref.translation;
    const Rotation3 delta_q = old_inverse * new_ref.rotation;
    Real angle = delta_q.get_angle();
    const Vec3 axis = delta_q.get_rotation_axis();
    if (angle > kPi) angle -= 2 * kPi;
    const Vec3 full_rotation = axis * angle;

    const int32_t space = teleported ? AGES_CLOTH_VELOCITY_SPACE_REFERENCE_BONE : c.velocity_scale_space;
    Rotation3 space_to_old_ref = Rotation3::identity();
    Vec3 space_delta;
    if (space == AGES_CLOTH_VELOCITY_SPACE_WORLD) {
        space_to_old_ref = old_inverse;
        space_delta = world_delta;
    } else if (space == AGES_CLOTH_VELOCITY_SPACE_COMPONENT) {
        space_to_old_ref = old_inverse * component_rotation;
        space_delta = component_rotation.unrotate_vector(world_delta);
    } else {
        space_delta = old_inverse.rotate_vector(world_delta);
    }
    auto to_space = [&](const Vec3& v) {
        if (space == AGES_CLOTH_VELOCITY_SPACE_WORLD) return v;
        if (space == AGES_CLOTH_VELOCITY_SPACE_COMPONENT) return component_rotation.unrotate_vector(v);
        return old_inverse.rotate_vector(v);
    };
    auto to_world = [&](const Vec3& v) {
        if (space == AGES_CLOTH_VELOCITY_SPACE_WORLD) return v;
        if (space == AGES_CLOTH_VELOCITY_SPACE_COMPONENT) return component_rotation.rotate_vector(v);
        return old_ref.rotation.rotate_vector(v);
    };
    // The scales are fractions of the motion that induce inertia; the context scale
    // (already 0 on a teleport) multiplies them.
    // 5.9 CalculateClampedVelocityScale with MaxVelocityScale 1.
    // dt 0 (paused or NO_SIMULATE): carry everything with the reference.
    auto ratio = [&](Real s) {
        if (teleported || !(dt > 0)) return Real(0);
        const Real combined = velocity_scale * s;
        return combined <= 1 ? combined : clampr(velocity_scale, 0, 1) * clampr(s, 0, 1);
    };
    const ages_vec3& s_lin = c.linear_velocity_scale;
    const Vec3 scales(s_lin.x, s_lin.y, s_lin.z);   // AGES-AXIS-OK: per-axis setting
    Vec3 applied_translation(0);
    for (int i = 0; i < 3; ++i) applied_translation[i] = ratio(scales[i]) * space_delta[i];
    Vec3 applied_rotation = full_rotation * ratio(c.angular_velocity_scale);

    if (dt > 0 && !teleported) {
        Vec3 velocity = applied_translation / dt;
        Vec3 angular = applied_rotation / dt;
        if (c.enable_linear_acceleration_clamping) {
            const Vec3 old_velocity = to_space(inst.applied_velocity);
            const ages_vec3& m = c.max_linear_acceleration;
            const Vec3 limit(m.x, m.y, m.z);   // AGES-AXIS-OK: per-axis setting
            for (int i = 0; i < 3; ++i) {
                const Real d = velocity[i] - old_velocity[i];
                const Real max_d = limit[i] * dt;
                if (limit[i] >= 0 && (d > max_d || d < -max_d)) velocity[i] = old_velocity[i] + (d > 0 ? max_d : -max_d);
            }
        }
        if (c.enable_linear_velocity_clamping) {
            const ages_vec3& m = c.max_linear_velocity;
            const Vec3 limit(m.x, m.y, m.z);   // AGES-AXIS-OK: per-axis setting
            for (int i = 0; i < 3; ++i)
                if (limit[i] >= 0) velocity[i] = clampr(velocity[i], -limit[i], limit[i]);
        }
        if (c.enable_angular_acceleration_clamping && c.max_angular_acceleration >= 0) {
            const Vec3 d = angular - inst.applied_angular_velocity;
            const Real max_d = c.max_angular_acceleration * dt;
            if (d.size_squared() > max_d * max_d) angular = inst.applied_angular_velocity + d * (max_d / d.size());
        }
        if (c.enable_angular_velocity_clamping && c.max_angular_velocity >= 0
            && angular.size_squared() > c.max_angular_velocity * c.max_angular_velocity)
            angular *= c.max_angular_velocity / angular.size();
        inst.applied_velocity = to_world(velocity);
        inst.applied_angular_velocity = angular;
        applied_translation = velocity * dt;
        applied_rotation = angular * dt;
    } else if (teleported) {
        inst.applied_velocity = Vec3(0);
        inst.applied_angular_velocity = Vec3(0);
    }

    const Vec3 delta_position = space_to_old_ref.rotate_vector(space_delta - applied_translation);
    const Vec3 delta_rotation = full_rotation - applied_rotation;
    const Real delta_angle = delta_rotation.size();
    RigidTransform3 delta = RigidTransform3::identity();
    delta.translation = delta_position * inv_scale;
    if (delta_angle > kKindaSmallNumber)
        delta.rotation = Rotation3::from_axis_angle(delta_rotation / delta_angle, delta_angle);

    ReferenceMotion out;
    out.pre_simulation = old_local.inverse() * delta * old_local;
    out.fictitious_angular_velocity = Vec3(0);
    const Real scale = clampr(c.fictitious_angular_scale, -1.e9f, 2);
    if (!teleported && dt > 0) {
        Vec3 displacement(0);
        if (c.fictitious_forces_model == AGES_CLOTH_FICTITIOUS_LEGACY)
            displacement = new_ref.transform_vector(delta_rotation) * scale;
        else if (c.fictitious_forces_model == AGES_CLOTH_FICTITIOUS_APPLIED_SCALE)
            displacement = new_ref.transform_vector(applied_rotation) * scale;
        else if (c.fictitious_forces_model == AGES_CLOTH_FICTITIOUS_FULL_SCALE)
            displacement = new_ref.transform_vector(full_rotation) * scale;
        out.fictitious_angular_velocity = displacement / dt;
    }
    out.reference_location = (new_ref.translation - new_origin) * inv_scale;
    return out;
}

void reset_to_animation(Instance& inst)
{
    for (int32_t i = 0; i < inst.particle_count(); ++i) {
        const uint32_t u = uint32_t(i);
        const Vec3 p = inst.animation_positions[u];
        inst.x[u] = p;
        inst.p_inv_m[u].p = p;
        inst.v[u] = Vec3(0);
        inst.v_prev[u] = Vec3(0);
        inst.old_animation_positions[u] = p;
        inst.interpolated_animation_positions[u] = p;
        inst.old_animation_normals[u] = inst.animation_normals[u];
        inst.interpolated_animation_normals[u] = inst.animation_normals[u];
        inst.animation_velocities[u] = Vec3(0);
        inst.normals[u] = inst.animation_normals[u];
    }
}

void substep(Instance& inst, const StepInput& in, const Parallel& par, const StepContext& ctx, const Vec3& fictitious,
             const Vec3& reference_location)
{
    const ages_cloth_config& cfg = *inst.config;
    const Real dt = ctx.dt;
    const Real alpha = Real(ctx.substep_index + 1) / Real(ctx.num_substeps);
    ParticlesRange p = inst.particles();
    BodyCollision* body = nullptr;
    SelfCollision* self = nullptr;
    if (inst.collision) {
        collision_kinematic_update(*inst.collision, alpha, dt);
        body = collision_body(*inst.collision);
        self = collision_self(*inst.collision);
    }

    for (int32_t i = 0; i < p.size; ++i) {
        p.interpolated_animation_positions[i] =
            p.old_animation_positions[i] + (p.animation_positions[i] - p.old_animation_positions[i]) * alpha;
        p.interpolated_animation_normals[i] =
            (p.old_animation_normals[i] + (p.animation_normals[i] - p.old_animation_normals[i]) * alpha).get_safe_normal();
        if (p.inv_m[i] == 0) {
            p.p_inv_m[i].p = p.interpolated_animation_positions[i];
            p.v[i] = p.animation_velocities[i];   // 5.9 kinematic update: seen by forces and damping
        }
    }

    external_forces_apply(inst.constraints, *inst.lod, cfg, p, in.world_gravity, in.wind_velocity, in.wind_density, dt,
                          solver_scale(in.component_to_world));
    if (fictitious.size_squared() > kSmallNumber) {
        for (int32_t i = 0; i < p.size; ++i)
            if (p.inv_m[i] != 0)
                p.v[i] -= Vec3::cross(fictitious, Vec3::cross(fictitious, p.x[i] - reference_location)) * dt;
    }
    local_damping_apply(p, cfg.local_damping_coefficient);
    global_damping_step(p, cfg.damping_coefficient, cfg.solver_frequency, dt);

    if (self && ctx.detect_self_collisions) self_collision_init(*self, p, ctx);
    constraints_begin_substep(inst.constraints, cfg, p);
    // 5.9 pre-substep rules: self intersection first, then the long-range tethers (once).
    if (self) self_intersection_pre_substep(*self, p, ctx);
    // 5.9 runs the tethers once per substep with NumLRAIterations = 1 for their stiffness.
    if (!runtime_tethers_off(inst.runtime)) tethers_apply(inst.constraints, *inst.lod, cfg, p, par, dt, 1);

    StepContext it = ctx;
    runtime_begin_iterations(inst.runtime, p, alpha);
    for (it.current_pbd_iteration = 0; it.current_pbd_iteration < ctx.num_pbd_iterations; ++it.current_pbd_iteration) {
        constraints_iterate(inst.constraints, *inst.lod, cfg, p, par, dt, ctx.num_pbd_iterations);
        if (body) {
            const CollisionParticlesRange colliders = collision_particles(*inst.collision);
            const ShapePools pools = collision_pools(*inst.collision);
            DebugContacts* debug = in.write_debug ? collision_debug_contacts(*inst.collision) : nullptr;
            body_collision_apply(*body, p, colliders, pools, it, ctx.num_pbd_iterations > 1, debug);
        }
        if (self) self_collision_apply(*self, p, it);
        runtime_iteration(inst.runtime, p, alpha);
    }
    runtime_end_iterations(inst.runtime, p);

    for (int32_t i = 0; i < p.size; ++i) {
        p.v[i] = (p.p_inv_m[i].p - p.x[i]) / dt;
        p.x[i] = p.p_inv_m[i].p;
    }
    if (self) self_intersection_post_substep(*self, p, ctx);
    runtime_end_substep(inst.runtime, inst, dt, solver_scale(in.component_to_world));
}

}  // namespace

void instance_step(Instance& inst, const StepInput& in, const Parallel& par, StepOutput& out)
{
    out = StepOutput{};
    out.bounds = inst.bounds;
    if (!inst.lod || !inst.config) return;
    const ages_cloth_config& cfg = *inst.config;
    const Real frame_dt = in.delta_time > 0 ? in.delta_time : Real(0);

    const Vec3 new_origin = cfg.use_local_space_simulation ? in.component_to_world.translation : Vec3(0);
    const Real inv_scale = Real(1) / solver_scale(in.component_to_world);
    RigidTransform3 to_solver = in.component_to_world;
    to_solver.translation = (to_solver.translation - new_origin) * inv_scale;
    to_solver.scale = Vec3(1);
    const RigidTransform3 new_ref = reference_transform(inst, in);

    const bool reset = !inst.has_state || inst.reset_requested || in.teleport == 2;
    const bool teleport = !reset && in.teleport == 1;

    // 5.9 time-step smoothing: the solver advances by the filtered dt (from 1/30 s)
    // and the velocity scale is rescaled to match.
    Real sim_dt = 0, velocity_scale = in.velocity_scale;
    if (frame_dt > 0) {
        inst.smoothed_dt += (frame_dt - inst.smoothed_dt) * kSmoothingAlpha;
        sim_dt = inst.smoothed_dt;
        velocity_scale *= sim_dt / frame_dt;
    }

    // Swap old/new animation data and skin the new pose.
    for (int32_t i = 0; i < inst.particle_count(); ++i) {
        inst.old_animation_positions[uint32_t(i)] = inst.animation_positions[uint32_t(i)];
        inst.old_animation_normals[uint32_t(i)] = inst.animation_normals[uint32_t(i)];
    }
    skin(inst, in, to_solver, par);
    if (inst.collision) {
        collision_set_parallel(*inst.collision, par);
        collision_set_record_debug(*inst.collision, in.write_debug);
        const WorldColliders world = {in.world_collider_shapes, in.world_collider_transforms, in.world_collider_count, 0};
        collision_begin_step(*inst.collision, in.bone_transforms, in.bone_count, to_solver, &world);
    }

    Vec3 fictitious(0), reference_location = (new_ref.translation - new_origin) * inv_scale;
    if (reset) {
        reset_to_animation(inst);
        inst.applied_velocity = Vec3(0);
        inst.applied_angular_velocity = Vec3(0);
        if (inst.collision) collision_reset_start_pose(*inst.collision);
        out.state_flags |= AGES_CLOTH_STATE_RESET;
    } else {
        const ReferenceMotion motion =
            reference_motion(inst, inst.reference_transform, new_ref, inst.local_space_location, new_origin,
                             in.component_to_world.rotation, inv_scale, sim_dt, velocity_scale, teleport);
        fictitious = motion.fictitious_angular_velocity;
        reference_location = motion.reference_location;
        const Vec3 delta_origin = (new_origin - inst.local_space_location) * inv_scale;
        const RigidTransform3& t = motion.pre_simulation;
        for (int32_t i = 0; i < inst.particle_count(); ++i) {
            const uint32_t u = uint32_t(i);
            inst.x[u] = t.transform_position_no_scale(inst.x[u]) - delta_origin;
            inst.p_inv_m[u].p = inst.x[u];
            inst.v[u] = t.transform_vector_no_scale(inst.v[u]);
            inst.old_animation_positions[u] = t.transform_position_no_scale(inst.old_animation_positions[u]) - delta_origin;
        }
        if (inst.collision) collision_pre_simulation_transform(*inst.collision, t, delta_origin);
        if (teleport) out.state_flags |= AGES_CLOTH_STATE_TELEPORTED;
    }

    runtime_begin_step(inst.runtime, inst, new_origin, inv_scale, reset);

    int32_t substeps = 0, iterations = 0;
    if (sim_dt > 0) {
        const int32_t max_substeps = cfg.subdivision_count < 1 ? 1
            : (cfg.subdivision_count > int32_t(AGES_CLOTH_MAX_SUBSTEPS) ? int32_t(AGES_CLOTH_MAX_SUBSTEPS)
                                                                         : cfg.subdivision_count);
        substeps = cfg.dynamic_substep_delta_time > 0
            ? round_clamped(sim_dt / cfg.dynamic_substep_delta_time, 1, max_substeps) : max_substeps;
        // Iterations depend on the frame time (5.9: at least one PBD iteration).
        if (cfg.iteration_count > 0) {
            const int32_t max_iterations = cfg.max_iteration_count < 1 ? 1
                : (cfg.max_iteration_count > int32_t(AGES_CLOTH_MAX_ITERATIONS) ? int32_t(AGES_CLOTH_MAX_ITERATIONS)
                                                                                : cfg.max_iteration_count);
            iterations = round_clamped(cfg.solver_frequency * sim_dt * Real(cfg.iteration_count), 1, max_iterations);
        } else {
            iterations = 1;
        }
        for (int32_t i = 0; i < inst.particle_count(); ++i)
            inst.animation_velocities[uint32_t(i)] =
                (inst.animation_positions[uint32_t(i)] - inst.old_animation_positions[uint32_t(i)]) / sim_dt;

        StepContext ctx = {};
        ctx.dt = sim_dt / Real(substeps);
        ctx.num_pbd_iterations = iterations;
        ctx.num_substeps = substeps;
        int32_t self_substeps = substeps;
        if (cfg.enable_num_self_collision_substeps)
            self_substeps = cfg.num_self_collision_substeps < 1 ? 1
                : (cfg.num_self_collision_substeps > substeps ? substeps : cfg.num_self_collision_substeps);
        const int32_t self_interval = (substeps - 1) / self_substeps + 1;
        // World accelerations and wind, in solver units.
        StepInput scaled = in;
        scaled.world_gravity = in.world_gravity * inv_scale;
        scaled.wind_velocity = in.wind_velocity * inv_scale;
        // Air drag and lift go with area * speed^2 / mass: area and mass are in component
        // units, so a larger scale needs more density to keep the same world acceleration.
        scaled.wind_density = in.wind_density * solver_scale(in.component_to_world);
        for (int32_t s = 0; s < substeps; ++s) {
            ctx.substep_index = s;
            ctx.time = Real(inst.time) + ctx.dt * Real(s + 1);
            ctx.detect_self_collisions = (s % self_interval) == 0;
            substep(inst, scaled, par, ctx, fictitious, reference_location);
        }
        inst.time += double(sim_dt);
    } else {
        // No advance: kinematic particles still follow the animation. The others hold still, so they hold no
        // velocity either: carrying the last frame's velocities through a long stop (off-screen) would throw the cloth
        // when it resumes.
        for (int32_t i = 0; i < inst.particle_count(); ++i) {
            const uint32_t u = uint32_t(i);
            inst.v[u] = Vec3(0);
            if (inst.inv_m[u] != 0) continue;
            inst.x[u] = inst.animation_positions[u];
            inst.p_inv_m[u].p = inst.x[u];
        }
        // Runtime pins still place their particles (a moved hand drags the cloth even unsimulated).
        ParticlesRange p = inst.particles();
        runtime_iteration(inst.runtime, p, Real(1));
        for (int32_t i = 0; i < inst.particle_count(); ++i)
            if (inst.inv_m[uint32_t(i)] != 0) inst.x[uint32_t(i)] = inst.p_inv_m[uint32_t(i)].p;
    }
    runtime_end_step(inst.runtime, substeps, reset);

    const LodView& lod = *inst.lod;
    if (lod.mesh.point_to_triangle_offsets.count == inst.particle_count() + 1)
        compute_vertex_normals(lod.mesh, inst.x.data(), inst.particle_count(), inst.normals.data());

    AABB3 bounds = AABB3::empty_aabb();
    for (int32_t i = 0; i < inst.particle_count(); ++i) bounds.grow_to_include(inst.x[uint32_t(i)]);

    inst.bounds = bounds;
    inst.reference_transform = new_ref;
    inst.local_space_location = new_origin;
    inst.component_to_world = in.component_to_world;
    inst.has_state = 1;
    inst.reset_requested = 0;
    inst.iterations_used = iterations;
    inst.substeps_used = substeps;
    inst.state_flags = out.state_flags;
    out.substeps = substeps;
    out.iterations = iterations;
    out.bounds = bounds;
}

}  // namespace cloth
}  // namespace ages
