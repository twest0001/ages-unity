// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Data and calls shared by track A (core) and track B (grass, foliage).
// Lead-owned: send changes to the lead. Includes no derived header.
#ifndef AGES_TERRAIN_INTERNAL_HPP
#define AGES_TERRAIN_INTERNAL_HPP

#include "ages/ages_terrain.h"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"

namespace ages::terrain {

// The function type behind a table member, so table entries can be declared as
// plain functions (their addresses are constants: no static constructors).
template <class T> struct FunctionOf;
template <class T> struct FunctionOf<T*> { using type = T; };

struct GrassState;   // per terrain; defined and owned by B
struct FoliageState; // per library; defined and owned by B (foliage set pool)
struct CoreState;    // per library; defined and owned by A (assets, views)

// LOD 0 data of one instance. Pointers stay valid until the next MAIN call that
// edits, creates or destroys.
struct Grid {
    ages_terrain_layout layout;
    uint32_t grid_x, grid_y;             // samples
    uint32_t quads_per_component;
    uint32_t layer_count;
    uint32_t lod_count;
    const uint16_t* heights;             // grid_x * grid_y
    const uint8_t* weights;              // layer_count planes of grid_x * grid_y
    const uint8_t* visibility;           // grid_x * grid_y, or null when solid
};

struct ComponentRange { float min_height, max_height; };

struct Terrain {
    uint64_t id;
    uint64_t asset_id;
    ages_vec3 origin;
    Grid grid;
    ages_terrain_lod_settings lod;
    ages_terrain_layer_desc layers[AGES_TERRAIN_MAX_LAYERS];
    Array<ComponentRange> component_range; // components_x * components_y, kept current by A
    uint32_t content_version;
    GrassState* grass;                   // null until B allocates it
    // Edit storage, owned by A. Empty until the first edit.
    Array<uint16_t> own_heights;
    Array<uint8_t> own_weights;
    Array<uint8_t> own_visibility;
    Array<uint8_t> dirty_components;     // 1 = differs from the asset (state save)
};

} // namespace ages::terrain

// The plugin context. A defines init/shutdown and fills `host`, `space` and
// `terrain_ids`; B only reads them and owns `foliage`.
struct ages_plugin_ctx {
    ages::Host host;
    ages_space space;
    ages::HandlePool terrain_ids;
    ages::terrain::Terrain* terrains[AGES_TERRAIN_MAX_TERRAINS]; // by handle index
    ages::terrain::FoliageState* foliage;
    ages::terrain::CoreState* core;

    explicit ages_plugin_ctx(const ages_host_api* api)
        : host(api), space(*api->space), terrain_ids(ages::Host(api), AGES_TERRAIN_MAX_TERRAINS), terrains{}, foliage(nullptr), core(nullptr) {}
};

namespace ages::terrain {

// ---- provided by A ---------------------------------------------------------

// Null for a stale or foreign handle.
Terrain* find_terrain(ages_plugin_ctx* ctx, ages_terrain_inst handle);

// origin + r * right + f * forward + u * up
inline ages_vec3 to_world(const ages_space& s, ages_vec3 origin, float r, float f, float u)
{
    return ages_vec3{origin.x + r * s.right.x + f * s.forward.x + u * s.up.x,
                     origin.y + r * s.right.y + f * s.forward.y + u * s.up.y,
                     origin.z + r * s.right.z + f * s.forward.z + u * s.up.z};
}
// Inverse of to_world: (x, y, z) = (right, forward, up).
inline ages_vec3 to_local(const ages_space& s, ages_vec3 origin, ages_vec3 p)
{
    const float x = p.x - origin.x, y = p.y - origin.y, z = p.z - origin.z;
    return ages_vec3{x * s.right.x + y * s.right.y + z * s.right.z,
                     x * s.forward.x + y * s.forward.y + z * s.forward.z,
                     x * s.up.x + y * s.up.y + z * s.up.z};
}

// Height (host units) and unit normal (local frame) at a local position, on the
// LOD 0 triangles. False outside the terrain.
bool surface_at(const Grid& grid, float right, float forward, float* out_height, ages_vec3* out_normal);
// Bilinear weight 0..1 of a layer; 0 outside or for NO_LAYER.
float weight_at(const Grid& grid, uint32_t layer, float right, float forward);
// Hole test at a local position.
bool hole_at(const Grid& grid, float right, float forward);
// True for a live view of this terrain.
bool view_belongs(ages_plugin_ctx* ctx, const Terrain& terrain, uint64_t view_id);
// True when the sphere may be visible (all planes, then max_distance).
bool sphere_visible(const ages_terrain_view_params& params, ages_vec3 center, float radius);

// ---- provided by B (A calls these) -----------------------------------------

ages_result grass_on_edit(ages_plugin_ctx* ctx, Terrain& terrain, const ages_terrain_dirty& dirty);
void grass_on_view_destroy(ages_plugin_ctx* ctx, Terrain& terrain, uint64_t view_id);
void vegetation_on_terrain_destroy(ages_plugin_ctx* ctx, Terrain& terrain); // grass and foliage sets
void vegetation_shutdown(ages_plugin_ctx* ctx);
// Chunks TRNG and TRNF. save writes them after A's chunks; load is offered every
// chunk A does not know and returns AGES_ERR_NOT_FOUND for one that is not B's.
bool vegetation_save(ages_plugin_ctx* ctx, BlobWriter& w);
ages_result vegetation_load_chunk(ages_plugin_ctx* ctx, BlobReader& r, const ages_state_chunk& chunk);
void vegetation_reset(ages_plugin_ctx* ctx); // after a failed load

// B's table entries, with the signatures of ages_terrain_api. B defines them as
// ordinary functions: ages_result AGES_CALL b_<name>(...).
#define AGES_TERRAIN_B_FN(name) FunctionOf<decltype(ages_terrain_api::name)>::type b_##name;
AGES_TERRAIN_B_FN(default_grass_variety)
AGES_TERRAIN_B_FN(default_foliage_type)
AGES_TERRAIN_B_FN(default_foliage_sim)
AGES_TERRAIN_B_FN(grass_set_varieties)
AGES_TERRAIN_B_FN(grass_set_exclusions)
AGES_TERRAIN_B_FN(grass_info)
AGES_TERRAIN_B_FN(grass_update)
AGES_TERRAIN_B_FN(grass_build_range)
AGES_TERRAIN_B_FN(foliage_simulate)
AGES_TERRAIN_B_FN(foliage_place)
AGES_TERRAIN_B_FN(foliage_set_create)
AGES_TERRAIN_B_FN(foliage_set_destroy)
AGES_TERRAIN_B_FN(foliage_add)
AGES_TERRAIN_B_FN(foliage_remove)
AGES_TERRAIN_B_FN(foliage_remove_radius)
AGES_TERRAIN_B_FN(foliage_set_info)
AGES_TERRAIN_B_FN(foliage_get)
AGES_TERRAIN_B_FN(foliage_cull_range)
#undef AGES_TERRAIN_B_FN

} // namespace ages::terrain

#endif // AGES_TERRAIN_INTERNAL_HPP
