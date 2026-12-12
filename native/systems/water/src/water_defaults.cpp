// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// default_*: the bracketed values of ages_water.h, in host units.
#include "water_internal.hpp"

namespace ages {
namespace water {

ages_result AGES_CALL default_world(ages_plugin_ctx* ctx, ages_water_world_desc* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(out, AGES_WATER_WORLD_DESC_VERSION);
    if (r != AGES_OK) return r;
    ages_water_world_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_WORLD_DESC_VERSION;
    d.gravity = 9.8f * ctx->frame.units_per_meter;
    d.water_density_kg_m3 = 1000.0f;
    d.water_drag = 1.0f;
    d.water_lift = 0.0f;
    d.max_subdivisions = 2;
    d.min_subdivision_volume_m3 = 1.953125f;
    *out = d;
    return AGES_OK;
}

ages_result AGES_CALL default_wave_gen(ages_plugin_ctx* ctx, ages_water_wave_gen* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(out, AGES_WATER_WAVE_GEN_VERSION);
    if (r != AGES_OK) return r;
    ages_water_wave_gen g = {};
    g.size = sizeof(g);
    g.version = AGES_WATER_WAVE_GEN_VERSION;
    g.num_waves = 16;
    g.min_wavelength_m = 5.21f;
    g.max_wavelength_m = 60.0f;
    g.wavelength_falloff = 2.0f;
    g.min_amplitude_m = 0.04f;
    g.max_amplitude_m = 0.8f;
    g.amplitude_falloff = 2.0f;
    g.direction_spread_rad = 1325.0f * (::ages::dmath::kPi / 180.0f);
    g.small_steepness = 0.4f;
    g.large_steepness = 0.2f;
    g.steepness_falloff = 1.0f;
    *out = g;
    return AGES_OK;
}

ages_result AGES_CALL default_body(ages_plugin_ctx* ctx, int32_t type, ages_water_body_desc* out)
{
    if (!ctx || type < AGES_WATER_BODY_RIVER || type > AGES_WATER_BODY_OCEAN) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(out, AGES_WATER_BODY_DESC_VERSION);
    if (r != AGES_OK) return r;
    const float u = ctx->frame.units_per_meter;
    ages_water_body_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_BODY_DESC_VERSION;
    d.type = type;
    d.flags = AGES_WATER_BODY_AUTO_TANGENTS;
    d.fixed_depth = 5.12f * u;
    d.target_wave_mask_depth = 20.48f * u;
    d.ocean_fallback_depth = 30.0f * u;
    *out = d;
    return AGES_OK;
}

ages_result AGES_CALL default_buoyancy(ages_plugin_ctx* ctx, ages_water_buoyancy* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(out, AGES_WATER_BUOYANCY_VERSION);
    if (r != AGES_OK) return r;
    ages_water_buoyancy b = {};
    b.size = sizeof(b);
    b.version = AGES_WATER_BUOYANCY_VERSION;
    b.flags = AGES_WATER_FLOAT_CENTER_ON_COM | AGES_WATER_FLOAT_RIVER_FORCES | AGES_WATER_FLOAT_WAVES;
    b.buoyancy_coefficient_n_m3 = 1000.0f;
    b.damp_n_s_m = 1000.0f;
    b.damp2_n_s2_m2 = 100.0f;
    b.ramp_min_speed_kmh = 20.0f;
    b.ramp_max_speed_kmh = 50.0f;
    b.ramp_max = 1.0f;
    b.max_force_n = 50000.0f;
    b.drag_coefficient = 20.0f;
    b.drag_coefficient2 = 0.01f;
    b.angular_drag_coefficient = 1.0f;
    b.max_drag_speed_kmh = 15.0f;
    b.shore_push_factor = 0.3f;
    b.river_path_width_m = 3.0f;
    b.max_shore_push_m_s2 = 3.0f;
    b.water_velocity_strength = 0.01f;
    b.max_water_accel_m_s2 = 100.0f;
    b.downstream_strength = 0.05f;
    b.downstream_stiffness = 20.0f;
    b.downstream_damping = 5.0f;
    b.downstream_max_accel = 10.0f;
    *out = b;
    return AGES_OK;
}

} // namespace water
} // namespace ages
