// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Argument checks for the foliage simulation (epic/wind_foliage.cpp).
#include "ages/core/host.hpp"
#include "ages/epic/ages_wind_foliage.hpp"
#include "wind_split.hpp"

namespace ages {
namespace wind {
namespace {

constexpr float kHalfPi = 1.57079632679490f;

bool finite_value(float v) { return v - v == 0.0f; }
bool within(float v, float lo, float hi) { return v >= lo && v <= hi; }  // false for NaN
bool finite_vec(ages_vec3 v) { return finite_value(v.x) && finite_value(v.y) && finite_value(v.z); }

bool curve_ok(const ages_wind_curve& c)
{
    if (c.count > AGES_WIND_CURVE_POINTS) return false;
    for (uint32_t i = 0; i < c.count; ++i) {
        if (!finite_value(c.x[i]) || !finite_value(c.y[i])) return false;
        if (i && !(c.x[i] >= c.x[i - 1])) return false;
    }
    return true;
}

ages_result check_types(const ages_wind_foliage_type* types, uint32_t type_count)
{
    if (!types || !type_count || type_count > AGES_WIND_MAX_FOLIAGE_TYPES) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < type_count; ++i) {
        const ages_wind_foliage_type& t = types[i];
        if (t.size < sizeof(ages_wind_foliage_type)) return AGES_ERR_INVALID_ARG;
        if (t.version != AGES_WIND_STRUCT_VERSION) return AGES_ERR_VERSION;
        const float huge = 1.0e9f;
        if (!within(t.collision_radius, 0, huge) || !within(t.shade_radius, 0, huge) ||
            !within(t.average_spread_distance, 0, huge) || !within(t.spread_variance, 0, huge) ||
            !within(t.max_initial_seed_offset, 0, huge) || !within(t.initial_seed_density, 0, 1.0e4f) ||
            !within(t.max_initial_age, 0, 1000) || !within(t.max_age, 0, 1000) || !finite_value(t.overlap_priority) ||
            !within(t.scale_min, 0, 1.0e4f) || !within(t.scale_max, 0, 1.0e4f) || t.num_steps < 0 ||
            t.num_steps > 100 || t.seeds_per_step < 0 || t.seeds_per_step > 100 ||
            !within(t.align_max_angle_rad, 0, 2.0f * kHalfPi) || !within(t.random_pitch_rad, 0, 2.0f * kHalfPi) ||
            !within(t.slope_min_rad, 0, 2.0f * kHalfPi) || !within(t.slope_max_rad, 0, 2.0f * kHalfPi) ||
            !finite_value(t.height_min) || !finite_value(t.height_max) || !finite_value(t.z_offset_min) ||
            !finite_value(t.z_offset_max) || !curve_ok(t.scale_curve) || !curve_ok(t.falloff_curve))
            return AGES_ERR_INVALID_ARG;
    }
    return AGES_OK;
}

ages_result check_tile(const ages_wind_tile_desc* tile)
{
    if (!tile || tile->size < sizeof(ages_wind_tile_desc)) return AGES_ERR_INVALID_ARG;
    if (tile->version != AGES_WIND_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!finite_vec(tile->origin) || !finite_vec(tile->falloff_center) || !within(tile->tile_size, 1e-3f, 1.0e9f) ||
        !within(tile->cell_size, 0, 1.0e9f) || !within(tile->falloff_radius, 0, 1.0e9f))
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

bool instances_ok(const ages_wind_foliage_instance* instances, uint32_t count, uint32_t type_count)
{
    if (count && !instances) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_wind_foliage_instance& in = instances[i];
        if (in.type >= type_count || !finite_vec(in.position) || !within(in.scale, 0, 1.0e4f) ||
            !finite_value(in.age))
            return false;
    }
    return true;
}

}  // namespace

void fill_default_foliage_type(const ages_space& space, ages_wind_foliage_type* out)
{
    const uint32_t size = out->size, version = out->version;
    const float metre = 1.0f / space.meters_per_unit;
    *out = ages_wind_foliage_type{};
    out->size = size;
    out->version = version;
    out->collision_radius = 1.0f * metre;
    out->shade_radius = 1.0f * metre;
    out->average_spread_distance = 0.5f * metre;
    out->spread_variance = 1.5f * metre;
    out->initial_seed_density = 1.0f;
    out->max_age = 10.0f;
    out->scale_min = 1.0f;
    out->scale_max = 3.0f;
    out->num_steps = 3;
    out->seeds_per_step = 3;
    out->flags = AGES_WIND_FOLIAGE_ALIGN_TO_NORMAL | AGES_WIND_FOLIAGE_RANDOM_YAW;
    out->slope_max_rad = 0.785398163397448f;
    out->height_min = -2621.44f * metre;
    out->height_max = 2621.44f * metre;
    out->falloff_curve.count = 1;  // keep everything
    out->falloff_curve.y[0] = 1.0f;
}

ages_result foliage_simulate(const ages_host_api& host, const ages_wind_foliage_type* types, uint32_t type_count,
                             const ages_wind_tile_desc* tile, const ages_wind_foliage_instance* blockers,
                             uint32_t blocker_count, ages_wind_foliage_instance* out, uint32_t capacity,
                             uint32_t* out_count)
{
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    ages_result result = check_types(types, type_count);
    if (result != AGES_OK) return result;
    if ((result = check_tile(tile)) != AGES_OK) return result;
    if (blocker_count > AGES_WIND_MAX_INSTANCES || !instances_ok(blockers, blocker_count, type_count))
        return AGES_ERR_INVALID_ARG;
    return foliage::simulate_tile(ages::Host(&host), types, type_count, *tile, blockers, blocker_count, out, capacity,
                                  out_count);
}

ages_result foliage_place(const ages_host_api& host, const ages_wind_foliage_type* types, uint32_t type_count,
                          const ages_wind_tile_desc* tile, const ages_wind_foliage_instance* instances,
                          const ages_wind_ground_hit* hits, uint32_t count, ages_transform* out_transforms,
                          uint32_t* out_source, uint32_t* out_count)
{
    if (!out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    ages_result result = check_types(types, type_count);
    if (result != AGES_OK) return result;
    if ((result = check_tile(tile)) != AGES_OK) return result;
    if (count > AGES_WIND_MAX_INSTANCES || !instances_ok(instances, count, type_count)) return AGES_ERR_INVALID_ARG;
    if (count && (!hits || !out_transforms || !out_source)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (hits[i].hit && (!finite_vec(hits[i].position) || !finite_vec(hits[i].normal))) return AGES_ERR_INVALID_ARG;
    foliage::place(*host.space, types, *tile, instances, hits, count, out_transforms, out_source, out_count);
    return AGES_OK;
}

}  // namespace wind
}  // namespace ages
