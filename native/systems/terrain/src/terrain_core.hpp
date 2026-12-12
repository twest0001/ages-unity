// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by track A's own source files.
#ifndef AGES_TERRAIN_CORE_HPP
#define AGES_TERRAIN_CORE_HPP

#include "terrain_internal.hpp"

namespace ages::terrain {

struct Asset {
    uint64_t id;
    ages_terrain_layout layout;
    uint32_t layer_count;
    uint32_t refs; // instances using it
    Array<uint16_t> heights;
    Array<uint8_t> weights;
    Array<uint8_t> visibility; // empty = solid
};

struct View {
    uint64_t terrain; // 0 = free slot
};

constexpr uint32_t kMaxViewSlots = AGES_TERRAIN_MAX_TERRAINS * AGES_TERRAIN_MAX_VIEWS;

struct CoreState {
    Asset* assets[AGES_TERRAIN_MAX_ASSETS];
    HandlePool view_ids;
    View views[kMaxViewSlots];
};

inline bool finite_f(float v) { return v - v == 0.0f; }
inline bool finite_v(ages_vec3 v) { return finite_f(v.x) && finite_f(v.y) && finite_f(v.z); }

// Samples per axis and sample count of a validated layout.
inline uint32_t quads_per_component(const ages_terrain_layout& l) { return l.subsections * (l.subsection_verts - 1u); }
inline uint64_t sample_count(const ages_terrain_layout& l)
{
    const uint64_t q = quads_per_component(l);
    return (l.components_x * q + 1u) * (l.components_y * q + 1u);
}
inline uint32_t component_count(const Grid& g) { return g.layout.components_x * g.layout.components_y; }

Asset* find_asset(ages_plugin_ctx* ctx, uint64_t id);
// Allocate an instance of `desc` in the record of handle id `id` (already
// allocated from terrain_ids). Used by create and state load.
ages_result create_instance(ages_plugin_ctx* ctx, uint64_t id, const ages_terrain_desc& desc);
void destroy_instance(ages_plugin_ctx* ctx, uint32_t index);
void update_component_range(Terrain& t, uint32_t component);
// Give the instance its own copy of heights, weights and visibility.
ages_result ensure_editable(ages_plugin_ctx* ctx, Terrain& t);
void destroy_views(ages_plugin_ctx* ctx, Terrain& t);

// A's table entries, defined as ages_result AGES_CALL a_<name>(...).
#define AGES_TERRAIN_A_FN(name) FunctionOf<decltype(ages_terrain_api::name)>::type a_##name;
AGES_TERRAIN_A_FN(default_terrain_desc)
AGES_TERRAIN_A_FN(asset_register)
AGES_TERRAIN_A_FN(asset_unregister)
AGES_TERRAIN_A_FN(terrain_create)
AGES_TERRAIN_A_FN(terrain_destroy)
AGES_TERRAIN_A_FN(terrain_info)
AGES_TERRAIN_A_FN(set_origin)
AGES_TERRAIN_A_FN(set_lod_settings)
AGES_TERRAIN_A_FN(set_layers)
AGES_TERRAIN_A_FN(component_bounds)
AGES_TERRAIN_A_FN(view_create)
AGES_TERRAIN_A_FN(view_destroy)
AGES_TERRAIN_A_FN(lod_range)
AGES_TERRAIN_A_FN(build_draw_list)
AGES_TERRAIN_A_FN(texels_range)
AGES_TERRAIN_A_FN(collision_info)
AGES_TERRAIN_A_FN(collision_range)
AGES_TERRAIN_A_FN(sample_range)
AGES_TERRAIN_A_FN(raycast_range)
AGES_TERRAIN_A_FN(edit_apply)
AGES_TERRAIN_A_FN(region_read)
AGES_TERRAIN_A_FN(region_write)
AGES_TERRAIN_A_FN(revert)
#undef AGES_TERRAIN_A_FN

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

} // namespace ages::terrain

#endif
