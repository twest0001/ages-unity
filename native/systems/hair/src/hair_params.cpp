// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Parameter validation and clamping. Idempotent: an accepted block passes
// unchanged, which the state loader relies on.
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

namespace {

bool clamp_float(float& v, float lo, float hi)
{
    if (!__builtin_isfinite(v)) return false;
    v = v < lo ? lo : (v > hi ? hi : v);
    return true;
}

void clamp_uint(uint32_t& v, uint32_t lo, uint32_t hi)
{
    v = v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

ages_result accept_params(const ages_hair_params& in, ages_hair_params* out)
{
    if (in.size < sizeof(ages_hair_params)) return AGES_ERR_INVALID_ARG;
    if (in.version != AGES_HAIR_PARAMS_VERSION) return AGES_ERR_VERSION;
    if (in.solver == AGES_HAIR_SOLVER_RODS) return AGES_ERR_UNSUPPORTED;
    if (in.solver != AGES_HAIR_SOLVER_NONE && in.solver != AGES_HAIR_SOLVER_SPRINGS) return AGES_ERR_INVALID_ARG;

    ages_hair_params p = in;
    p.size = (uint32_t)sizeof(ages_hair_params);
    p._pad0 = 0u;
    p.flags &= (1u << 7) - 1u; // AGES_HAIR_PARAM_*
    clamp_uint(p.steps_per_second, 30u, 1000u);
    clamp_uint(p.max_steps_per_frame, 1u, 16u);
    clamp_uint(p.iterations, 1u, 64u);
    clamp_uint(p.viscosity_grid, 4u, 64u);

    bool ok = true;
    for (int i = 0; i < 3; ++i) {
        ok &= clamp_float(p.gravity_m_s2[i], -1000.0f, 1000.0f);
        ok &= clamp_float(p.air_velocity_m_s[i], -1000.0f, 1000.0f);
    }
    ok &= clamp_float(p.air_drag, 0.0f, 1.0f);
    ok &= clamp_float(p.linear_velocity_scale, 0.0f, 1.0f);
    ok &= clamp_float(p.angular_velocity_scale, 0.0f, 1.0f);
    ok &= clamp_float(p.teleport_distance_m, 0.0f, 1.0e6f);
    ok &= clamp_float(p.stretch_damping, 0.0f, 1.0f);
    ok &= clamp_float(p.bend_damping, 0.0f, 1.0f);
    ok &= clamp_float(p.stretch_stiffness_gpa, 1.0e-6f, 1000.0f);
    ok &= clamp_float(p.bend_stiffness_gpa, 0.0f, 1000.0f);
    ok &= clamp_float(p.static_friction, 0.0f, 1.0f);
    ok &= clamp_float(p.kinetic_friction, 0.0f, 1.0f);
    ok &= clamp_float(p.collision_radius_mm, 0.0f, 100.0f);
    ok &= clamp_float(p.thickness_mm, 0.001f, 10.0f);
    ok &= clamp_float(p.density_g_cm3, 0.01f, 100.0f);
    ok &= clamp_float(p.viscosity, 0.0f, 1.0f);
    ok &= clamp_float(p.gravity_preloading, 0.0f, 1.0f);
    for (uint32_t i = 0u; i < AGES_HAIR_CURVE_SAMPLES; ++i) {
        ok &= clamp_float(p.bend_scale[i], 0.0f, 1.0f);
        ok &= clamp_float(p.stretch_scale[i], 0.0f, 1.0f);
        ok &= clamp_float(p.radius_scale[i], 0.0f, 1.0f);
        ok &= clamp_float(p.thickness_scale[i], 0.01f, 1.0f);
    }
    if (!ok) return AGES_ERR_INVALID_ARG;
    *out = p;
    return AGES_OK;
}

} // namespace hair
} // namespace ages
