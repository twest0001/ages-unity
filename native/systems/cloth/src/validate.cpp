// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Argument validation shared by the ABI glue (DESIGN section 5.3).
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

bool fin(float f) { return __builtin_isfinite(f); }
bool weighted(const ages_cloth_weighted& w) { return fin(w.low) && fin(w.high); }
bool flag(uint32_t v) { return v <= 1; }

}  // namespace

bool finite3(const ages_vec3& v) { return fin(v.x) && fin(v.y) && fin(v.z); }

// Reads at most sizeof(ages_cloth_config) bytes, which a v1 caller must provide.
ages_result validate_config(const void* config, ages_cloth_config* out)
{
    if (!config) return AGES_ERR_INVALID_ARG;
    uint32_t head[2];
    memcpy(head, config, sizeof head);
    if (head[0] < sizeof(ages_cloth_config)) return AGES_ERR_INVALID_ARG;
    if (head[1] != AGES_CLOTH_CONFIG_VERSION) return AGES_ERR_VERSION;
    ages_cloth_config c;
    memcpy(&c, config, sizeof c);
    c.size = sizeof c;

    const float scalars[] = {
        c.uniform_mass, c.total_mass, c.density, c.min_per_particle_mass, c.buckling_ratio, c.volume_stiffness,
        c.shape_target_stiffness, c.collision_thickness, c.friction_coefficient, c.self_collision_thickness,
        c.self_collision_friction, c.self_collision_sphere_radius, c.self_collision_sphere_stiffness,
        c.self_collision_sphere_radius_cull_multiplier, c.damping_coefficient, c.local_damping_coefficient,
        c.gravity_scale, c.angular_velocity_scale, c.max_angular_velocity, c.max_angular_acceleration,
        c.fictitious_angular_scale, c.solver_frequency, c.dynamic_substep_delta_time};
    for (float f : scalars)
        if (!fin(f)) return AGES_ERR_INVALID_ARG;
    const ages_cloth_weighted weights[] = {
        c.edge_stiffness, c.bending_stiffness, c.buckling_stiffness, c.flatness_ratio, c.area_stiffness,
        c.tether_stiffness, c.tether_scale, c.drag, c.outer_drag, c.lift, c.outer_lift, c.pressure,
        c.anim_drive_stiffness, c.anim_drive_damping};
    for (const ages_cloth_weighted& w : weights)
        if (!weighted(w)) return AGES_ERR_INVALID_ARG;
    if (!finite3(c.gravity) || !finite3(c.linear_velocity_scale) || !finite3(c.max_linear_velocity)
        || !finite3(c.max_linear_acceleration))
        return AGES_ERR_INVALID_ARG;
    if (!flag(c.use_bending_elements) || !flag(c.use_geodesic_distance) || !flag(c.use_ccd)
        || !flag(c.use_self_collisions) || !flag(c.use_self_intersections) || !flag(c.use_self_collision_spheres)
        || !flag(c.use_legacy_backstop) || !flag(c.use_point_based_wind_model) || !flag(c.enable_outer_drag)
        || !flag(c.enable_outer_lift) || !flag(c.use_gravity_override) || !flag(c.enable_linear_velocity_clamping)
        || !flag(c.enable_linear_acceleration_clamping) || !flag(c.enable_angular_velocity_clamping)
        || !flag(c.enable_angular_acceleration_clamping) || !flag(c.use_local_space_simulation)
        || !flag(c.use_xpbd_constraints) || !flag(c.enable_num_self_collision_substeps))
        return AGES_ERR_INVALID_ARG;
    if (c.mass_mode < AGES_CLOTH_MASS_UNIFORM || c.mass_mode > AGES_CLOTH_MASS_DENSITY
        || c.velocity_scale_space < AGES_CLOTH_VELOCITY_SPACE_WORLD
        || c.velocity_scale_space > AGES_CLOTH_VELOCITY_SPACE_REFERENCE_BONE
        || c.fictitious_forces_model < AGES_CLOTH_FICTITIOUS_NONE
        || c.fictitious_forces_model > AGES_CLOTH_FICTITIOUS_FULL_SCALE)
        return AGES_ERR_INVALID_ARG;
    if (c.iteration_count < 0 || c.iteration_count > int32_t(AGES_CLOTH_MAX_ITERATIONS) || c.max_iteration_count < 1
        || c.max_iteration_count > int32_t(AGES_CLOTH_MAX_ITERATIONS) || c.subdivision_count < 1
        || c.subdivision_count > int32_t(AGES_CLOTH_MAX_SUBSTEPS) || c.num_self_collision_substeps < 1
        || c.solver_frequency <= 0.f || c.dynamic_substep_delta_time < 0.f)
        return AGES_ERR_INVALID_ARG;
    if (out) *out = c;
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
