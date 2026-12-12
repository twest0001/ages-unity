// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the water plugin. Our own code: nothing here is ported.
#ifndef AGES_WATER_INTERNAL_HPP
#define AGES_WATER_INTERNAL_HPP

#include <stddef.h>
#include <string.h>

#include "ages/core/core.hpp"
#include "src/water_core.h"

namespace ages {
namespace water {

using ::ages::Array;
using ::ages::HandlePool;
using ::ages::Host;

inline bool finite(float v) { return __builtin_isfinite(v); }
inline bool finite(double v) { return __builtin_isfinite(v); }
inline bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); } // AGES-AXIS-OK: every component
inline bool finite(const ages_quat& q) { return finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w); } // AGES-AXIS-OK: every component

// The size/version prefix of every extensible struct.
template <class T>
ages_result check_struct(const T* p, uint32_t version)
{
    if (!p || p->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return p->version == version ? AGES_OK : AGES_ERR_VERSION;
}

// ---- spline ------------------------------------------------------------------

// One vertex of a tessellated spline.
struct SplineVertex {
    ages_vec3 position;
    ages_vec3 direction; // unit
    ages_vec3 up;        // unit, orthogonal to direction
    float x, y;          // wave-plane coordinates of position
    float width, depth, velocity;
};

struct SplineClosest {
    ages_vec3 position;
    ages_vec3 direction;
    ages_vec3 up;
    float width, depth, velocity;
    float plane_distance; // horizontal distance from the query point
};

struct Spline {
    Array<SplineVertex> vertices; // closed splines repeat the first vertex at the end
    Array<uint32_t> cell_start;   // cells_x * cells_y + 1
    Array<uint32_t> cell_items;   // segment indices
    float min_x = 0, min_y = 0, max_x = 0, max_y = 0; // of the vertices
    float cell = 1;
    uint32_t cells_x = 0, cells_y = 0;
    float length = 0;

    void init(Host host)
    {
        vertices.init(host);
        cell_start.init(host);
        cell_items.init(host);
    }
};

// `points` are validated. Returns false when out of memory.
bool spline_build(Spline& s, const Frame& frame, const ages_water_spline_point* points, uint32_t count, bool closed,
                  bool auto_tangents);
// Closest point of the polyline to `position` (3D distance). The spline has at least one segment.
void spline_closest(const Spline& s, const Frame& frame, const ages_vec3& position, SplineClosest& out);

// ---- assets ------------------------------------------------------------------

struct WaveSet {
    Array<ages_water_wave> waves;
    uint32_t users = 0; // bodies referring to it
};

struct Terrain {
    uint64_t id = 0;
    uint32_t columns = 0, rows = 0;
    ages_vec3 origin = {0, 0, 0};
    float spacing = 1;
    Array<float> heights;
};

struct Hull {
    uint64_t id = 0;
    Array<ages_vec3> vertices;
    Array<uint32_t> face_vertex_counts;
    Array<uint32_t> face_indices;
    Array<uint32_t> edges; // 2 per edge
};

// ---- bodies ------------------------------------------------------------------

struct Body {
    ages_water_body_desc desc; // scalar copy; its pointers are null
    Array<ages_water_spline_point> points;
    Array<uint32_t> island_counts;
    Array<ages_vec3> island_points;
    // Derived; rebuilt on set and load.
    Spline spline;
    Array<float> island_xy; // wave-plane pairs, in island_points order
    Array<Wave> waves;      // prepared with the world's gravity
    float max_wave_height = 0;
    float flat_height = 0;  // lake and ocean, with height_offset
    float min_height = 0, max_height = 0; // of the surface, with waves
    float max_half_width = 0;
    uint32_t dense_index = 0; // position in id order

    void init(Host host)
    {
        points.init(host);
        island_counts.init(host);
        island_points.init(host);
        spline.init(host);
        island_xy.init(host);
        waves.init(host);
    }
};

// ---- floaters ----------------------------------------------------------------

struct Floater {
    ages_water_floater_desc desc; // scalar copy; its pointers are null
    Array<ages_water_pontoon> pontoons;
    Array<ages_water_shape> shapes;
    uint32_t in_water = 0; // committed by step_end
    uint32_t stamp = 0;    // last step that listed it

    void init(Host host)
    {
        pontoons.init(host);
        shapes.init(host);
    }
};

struct StepItem {
    uint32_t floater;      // slot index
    uint32_t debug_offset;
    uint32_t in_water;     // written by step_range
    uint32_t ran;
};

// ---- world and context ---------------------------------------------------------

struct World {
    ages_water_world_desc desc;
    HandlePool bodies, floaters;
    Array<Body*> body_data;       // indexed by HandlePool::index; null when free
    Array<Floater*> floater_data;
    Array<ages_water_exclusion> exclusions;

    ages_water_surface_desc surface_desc;
    SurfaceTree* tree = nullptr;
    uint32_t has_surface = 0;     // surface_desc is meaningful

    // The open step.
    uint32_t stepping = 0;
    uint32_t step_stamp = 0;
    double time = 0;
    float dt = 0;
    Array<ages_water_floater_state> states;
    Array<StepItem> items;
    Array<ages_water_debug_pontoon> debug_next, debug_last;

    void init(Host host)
    {
        bodies.init(host, AGES_WATER_MAX_BODIES);
        floaters.init(host, AGES_WATER_MAX_FLOATERS);
        body_data.init(host);
        floater_data.init(host);
        exclusions.init(host);
        states.init(host);
        items.init(host);
        debug_next.init(host);
        debug_last.init(host);
    }
};

} // namespace water
} // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::water::Frame frame;
    ::ages::HandlePool worlds, wave_sets;
    ::ages::Array<::ages::water::World*> world_data;      // indexed by HandlePool::index
    ::ages::Array<::ages::water::WaveSet*> wave_data;
    ::ages::Array<::ages::water::Terrain*> terrains;      // unordered, by id
    ::ages::Array<::ages::water::Hull*> hulls;            // sorted by id

    explicit ages_plugin_ctx(::ages::Host h);
};

namespace ages {
namespace water {

// water_assets.cpp
WaveSet* find_waves(ages_plugin_ctx* ctx, ages_water_waves id);
const Terrain* find_terrain(const ages_plugin_ctx* ctx, uint64_t id);
bool find_hull(const void* ctx, uint64_t id, HullView& out); // HullLookup::find
bool terrain_height(const Terrain& t, const Frame& frame, const ages_vec3& position, float& out);
ages_result waves_add(ages_plugin_ctx* ctx, const ages_water_wave* waves, uint32_t count, ages_water_waves* out);
bool wave_ok(const ages_water_wave& w);
void release_assets(ages_plugin_ctx* ctx);

// water_bodies.cpp
World* find_world(ages_plugin_ctx* ctx, ages_water_world id);
Body* find_body(World& world, ages_water_body id);
bool world_desc_ok(const ages_water_world_desc& d);
// Validates `desc` and fills a new body, which the caller owns (body_free).
ages_result body_make(ages_plugin_ctx* ctx, const World& world, const ages_water_body_desc& desc, Body** out);
void body_free(ages_plugin_ctx* ctx, Body* body);       // also drops its wave set reference
bool body_prepare_waves(ages_plugin_ctx* ctx, const World& world, Body& body);
void bodies_reindex(World& world);
bool exclusion_ok(const ages_water_exclusion& e);

// water_query.cpp
struct SampleContext {
    const ages_plugin_ctx* ctx;
    const World* world;
};
void sample_world(const void* self, const ages_vec3& position, double time, uint32_t query_flags,
                  ages_water_sample& out, RiverInfo* river); // Sampler::sample

// water_buoyancy.cpp
ages_result floater_make(ages_plugin_ctx* ctx, const ages_water_floater_desc& desc, Floater** out);
void floater_free(ages_plugin_ctx* ctx, Floater* floater);

// water_surface.cpp
bool surface_desc_ok(const ages_water_surface_desc& d);
ages_result surface_rebuild(ages_plugin_ctx* ctx, World& world, const ages_water_surface_desc& desc);
void surface_release(World& world);

// water_bodies.cpp: destroy a world and everything in it.
void world_free(ages_plugin_ctx* ctx, World* world);

// Table functions, grouped by file.
ages_result AGES_CALL default_world(ages_plugin_ctx*, ages_water_world_desc*);
ages_result AGES_CALL default_wave_gen(ages_plugin_ctx*, ages_water_wave_gen*);
ages_result AGES_CALL default_body(ages_plugin_ctx*, int32_t, ages_water_body_desc*);
ages_result AGES_CALL default_buoyancy(ages_plugin_ctx*, ages_water_buoyancy*);
ages_result AGES_CALL world_create(ages_plugin_ctx*, const ages_water_world_desc*, ages_water_world*);
ages_result AGES_CALL world_destroy(ages_plugin_ctx*, ages_water_world);
ages_result AGES_CALL world_set(ages_plugin_ctx*, ages_water_world, const ages_water_world_desc*);
ages_result AGES_CALL waves_create_generated(ages_plugin_ctx*, const ages_water_wave_gen*, ages_water_waves*);
ages_result AGES_CALL waves_create_explicit(ages_plugin_ctx*, const ages_water_wave*, uint32_t, ages_water_waves*);
ages_result AGES_CALL waves_destroy(ages_plugin_ctx*, ages_water_waves);
ages_result AGES_CALL waves_get(ages_plugin_ctx*, ages_water_waves, ages_water_wave*, uint32_t, uint32_t*);
ages_result AGES_CALL terrain_register(ages_plugin_ctx*, uint64_t, const ages_water_terrain_desc*);
ages_result AGES_CALL terrain_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL hull_register(ages_plugin_ctx*, uint64_t, const ages_water_hull_desc*);
ages_result AGES_CALL hull_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL body_create(ages_plugin_ctx*, ages_water_world, const ages_water_body_desc*, ages_water_body*);
ages_result AGES_CALL body_set(ages_plugin_ctx*, ages_water_world, ages_water_body, const ages_water_body_desc*);
ages_result AGES_CALL body_destroy(ages_plugin_ctx*, ages_water_world, ages_water_body);
ages_result AGES_CALL body_info(ages_plugin_ctx*, ages_water_world, ages_water_body, ages_water_body_info*);
ages_result AGES_CALL exclusion_set(ages_plugin_ctx*, ages_water_world, const ages_water_exclusion*, uint32_t);
ages_result AGES_CALL query(ages_plugin_ctx*, ages_water_world, double, const ages_vec3*, uint32_t, uint32_t,
                            ages_water_sample*);
ages_result AGES_CALL floater_create(ages_plugin_ctx*, ages_water_world, const ages_water_floater_desc*,
                                     ages_water_floater*);
ages_result AGES_CALL floater_set(ages_plugin_ctx*, ages_water_world, ages_water_floater,
                                  const ages_water_floater_desc*);
ages_result AGES_CALL floater_destroy(ages_plugin_ctx*, ages_water_world, ages_water_floater);
ages_result AGES_CALL step_begin(ages_plugin_ctx*, ages_water_world, double, float, const ages_water_floater_state*,
                                 uint32_t);
ages_result AGES_CALL step_range(ages_plugin_ctx*, ages_water_world, uint32_t, uint32_t, ages_water_floater_result*);
ages_result AGES_CALL step_end(ages_plugin_ctx*, ages_water_world);
ages_result AGES_CALL surface_build(ages_plugin_ctx*, ages_water_world, const ages_water_surface_desc*);
ages_result AGES_CALL surface_select(ages_plugin_ctx*, ages_water_world, const ages_water_select_params*,
                                     ages_water_tile*, uint32_t, uint32_t*);
ages_result AGES_CALL gpu_data(ages_plugin_ctx*, ages_water_world, ages_water_gpu_body*, uint32_t, uint32_t*,
                               ages_water_gpu_wave*, uint32_t, uint32_t*);
ages_result AGES_CALL info_bake_range(ages_plugin_ctx*, ages_water_world, const ages_water_info_desc*, uint32_t,
                                      uint32_t, ages_water_info_texel*);
ages_result AGES_CALL debug_snapshot(ages_plugin_ctx*, ages_water_world, ages_water_debug_pontoon*, uint32_t,
                                     uint32_t*);

// water_state.cpp
void state_clear(ages_plugin_ctx* ctx); // destroy all worlds and wave sets
ages_result AGES_CALL state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL state_load(ages_plugin_ctx*, const void*, uint64_t);

} // namespace water
} // namespace ages

#endif
