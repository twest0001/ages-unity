// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Argument checks for the skeleton bake (epic/wind_bake.cpp).
#include "ages/core/dmath.hpp"
#include "ages/core/host.hpp"
#include "ages/epic/ages_wind_bake.hpp"
#include "wind_split.hpp"

namespace ages {
namespace wind {
namespace {

bool finite_value(float v) { return v - v == 0.0f; }
bool non_negative_value(float v) { return finite_value(v) && v >= 0.0f; }
bool finite_vec(ages_vec3 v) { return finite_value(v.x) && finite_value(v.y) && finite_value(v.z); }

bool input_ok(const ages_wind_bake_input& in)
{
    if (!in.bone_parent || !in.bone_bind || !in.bone_group) return false;
    if (!in.bone_count || in.bone_count > AGES_WIND_MAX_BONES) return false;
    if (!in.group_count || in.group_count > AGES_WIND_MAX_GROUPS) return false;
    if (in.index_count % 3u != 0u || in.index_count > (1u << 26) || in.vertex_count > (1u << 25)) return false;
    if (in.index_count && (!in.indices || !in.positions || !in.vertex_bone || !in.vertex_count)) return false;
    if (in.vertex_count && (!in.positions || !in.vertex_bone)) return false;
    if (!non_negative_value(in.density_kg_m3) || !non_negative_value(in.leaf_areal_density_kg_m2) ||
        !non_negative_value(in.leaf_double_sided_factor) || !non_negative_value(in.self_occlusion_scale) ||
        !non_negative_value(in.min_bone_radius_m) || !non_negative_value(in.meters_per_unit))
        return false;
    for (uint32_t i = 0; i < in.bone_count; ++i) {
        const int32_t parent = in.bone_parent[i];
        if (i == 0u ? parent != -1 : (parent < 0 || uint32_t(parent) >= i)) return false;
        if (in.bone_group[i] >= in.group_count) return false;
        const ages_transform& t = in.bone_bind[i];
        const float norm = t.rot.x * t.rot.x + t.rot.y * t.rot.y + t.rot.z * t.rot.z + t.rot.w * t.rot.w;
        if (!finite_vec(t.pos) || !finite_value(norm) || !(norm > 1e-6f)) return false;
    }
    for (uint32_t i = 0; i < in.vertex_count; ++i)
        if (!finite_vec(in.positions[i]) || in.vertex_bone[i] >= in.bone_count) return false;
    for (uint32_t i = 0; i < in.index_count; ++i)
        if (in.indices[i] >= in.vertex_count) return false;
    return true;
}

}  // namespace

void fill_default_bake_input(ages_wind_bake_input* out)
{
    const uint32_t size = out->size, version = out->version;
    *out = ages_wind_bake_input{};
    out->size = size;
    out->version = version;
    out->density_kg_m3 = 700.0f;
    out->leaf_areal_density_kg_m2 = 0.6f;
    out->leaf_double_sided_factor = 0.5f;
    out->self_occlusion_scale = 0.471f;
    out->min_bone_radius_m = 0.005f;
}

ages_result bake_skeleton(const ages_host_api& host, const ages_wind_bake_input* input, const ages_writer* out)
{
    if (!input || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (input->size < sizeof(ages_wind_bake_input)) return AGES_ERR_INVALID_ARG;
    if (input->version != AGES_WIND_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!input_ok(*input)) return AGES_ERR_INVALID_ARG;
    const float unit = input->meters_per_unit > 0.0f ? input->meters_per_unit : host.space->meters_per_unit;
    return bake::build_skeleton(ages::Host(&host), *input, unit, host.space->up, *out);
}

}  // namespace wind
}  // namespace ages
