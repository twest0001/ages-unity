// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The seam between our own code (src/, track A) and the code ported from Unreal
// Engine (epic/, track B). This header is our own and holds declarations and
// plain data only: no ported code goes here.
//
// Rules:
//   - src/ implements the "core provides" functions; epic/ implements the
//     "epic provides" functions. Neither includes the other's private headers.
//   - epic/ never reaches into the world's containers: everything it needs
//     arrives through these structs and callbacks.
//   - Lengths and speeds here are in host units, times in seconds, angles in
//     radians, unless a name says otherwise.
//   - A change to this header is agreed between tracks A and B through the lead.
#ifndef AGES_WATER_CORE_H
#define AGES_WATER_CORE_H

#include "ages/ages_water.h"

namespace ages {
namespace water {

// The host's axes. Wave plane: x = dot(p, forward), y = dot(p, right).
struct Frame {
    ages_vec3 up, forward, right;
    float units_per_meter; // 1 / space.meters_per_unit
};

// ---- maths ----------------------------------------------------------------

// core provides: exp and pow that give the same bits on every platform (the C
// libraries differ). pow_det takes base >= 0; pow_det(0, 0) is 1.
float exp_det(float x);
float pow_det(float base, float exponent);
float log2_det(float x); // x > 0

// ---- waves ---------------------------------------------------------------

// A wave ready to evaluate, in host units.
struct Wave {
    float dir_x, dir_y;  // unit, wave plane
    float wavelength;
    float amplitude;
    float steepness;
    float k;             // 2 pi / wavelength
    float omega;         // sqrt(gravity * k), rad/s
    float wka;           // amplitude * k
    float q;             // horizontal displacement, steepness / k
};

struct WaveSetView {
    const Wave* waves;   // may be null when count is 0
    uint32_t count;
    float max_height;    // sum of amplitudes
};

// epic provides: UE's simple generator. `out` holds gen->num_waves waves.
// `gen` is already validated.
void generate_waves(const ages_water_wave_gen& gen, ages_water_wave* out);
// epic provides: fills `out` from an ABI wave (metres) and gravity (units/s^2).
void prepare_wave(const ages_water_wave& in, float units_per_meter, float gravity, Wave& out);
// epic provides: height above the water plane at (x, y); out_normal is in wave
// plane axes (x, y, up). `simple` skips the steepness correction and the normal
// (out_normal = 0,0,1).
float wave_height(const WaveSetView& set, float x, float y, double time, bool simple, float out_normal[3]);
// epic provides: 0..1 fade of waves in shallow water.
float wave_attenuation(float water_depth, float target_mask_depth);

// ---- one body at one point ------------------------------------------------

// What the core knows about a body at a query point (geometry only; the rules
// that turn it into a sample are ported).
struct BodyHit {
    int32_t type;               // AGES_WATER_BODY_*
    float point_height;         // dot(position, up)
    float plane_height;         // river: spline height at the closest key;
                                // lake, ocean: the body's flat height.
                                // Both include height_offset.
    ages_vec3 plane_normal;     // river: spline up at the key; else frame up
    float spline_depth;         // depth at the closest key
    ages_vec3 flow;             // spline direction * speed at the closest key
    int32_t has_terrain;        // a height grid covers the point
    float terrain_height;
    float ocean_fallback_depth;
    float fixed_depth;
    float target_wave_mask_depth;
    int32_t excluded;
    int32_t has_waves;          // lake or ocean with a non-empty set, waves enabled
    WaveSetView waves;
};

// epic provides: apply UE's query rules. Fills every field of `out` except
// `body`; sets flags HAS_BODY, IN_WATER, EXCLUDED. `query_flags` are
// AGES_WATER_QUERY_*.
void evaluate_body(const Frame& frame, const ages_vec3& position, const BodyHit& hit, double time,
                   uint32_t query_flags, ages_water_sample& out);

// ---- sampling across bodies ------------------------------------------------

// River facts for the current and shore forces.
struct RiverInfo {
    int32_t is_river;           // the chosen body is a river
    ages_vec3 spline_point;     // closest point on the spline
    ages_vec3 spline_direction; // unit
    float speed;                // units/s
};

// core provides: evaluate every body covering `position` with evaluate_body and
// return the one with the greatest immersion (flags = 0 when none covers it).
// `river` may be null. Thread-safe: READ.
struct Sampler {
    const void* self;
    void (*sample)(const void* self, const ages_vec3& position, double time, uint32_t query_flags,
                   ages_water_sample& out, RiverInfo* river);
};

// ---- buoyancy --------------------------------------------------------------

struct FloaterView {
    const ages_water_pontoon* pontoons;
    uint32_t pontoon_count;
    const float* pontoon_weights;  // from pontoon_weights(), for the enabled mask
    const ages_water_shape* shapes;
    uint32_t shape_count;
    const ages_water_buoyancy* params;
    uint32_t previous_in_water;    // mask committed by the last step
};

struct HullView {
    const ages_vec3* vertices;
    uint32_t vertex_count;
    const uint32_t* face_vertex_counts;
    const uint32_t* face_indices;
    uint32_t face_count;
    const uint32_t* edges;         // 2 indices per edge, built by the core
    uint32_t edge_count;
};

struct HullLookup {
    const void* self;
    bool (*find)(const void* self, uint64_t hull_id, HullView& out);
};

struct ShapeWater {
    float density;                 // kg / unit^3
    float drag, lift;
    float gravity;                 // units / s^2
    uint32_t max_subdivisions;
    float min_subdivision_volume;  // units^3
};

// core provides (our own minimum-norm solve): weights for the pontoons set in
// `mask`, summing to 1, with the weighted wave-plane position on the centre of
// mass. `local_com` is the centre of mass in body space.
void pontoon_weights(const Frame& frame, const ages_water_pontoon* pontoons, uint32_t count, uint32_t mask,
                     const ages_vec3& local_com, uint32_t params_flags, float* out_weights);

// The state handed to both has pontoon_mask resolved (never 0 when there are
// pontoons). With AGES_WATER_FLOAT_CENTER_ON_COM a pontoon's position is relative
// to the centre of mass: world = center_of_mass + rotation * position; without
// it, world = state.position + rotation * pontoon.position.
// In `debug` the core presets `floater` and `pontoon`; epic fills the rest.
//
// epic provides: both fill every field of `out` except `floater`,
// entered_mask and exited_mask (the core derives those from in_water_mask).
// RANGE-safe: no shared writes.
void float_pontoons(const Frame& frame, const FloaterView& floater, const ages_water_floater_state& state,
                    double time, float dt, const Sampler& water, ages_water_floater_result& out,
                    ages_water_debug_pontoon* debug /* pontoon_count entries or null */);
void float_shapes(const Frame& frame, const FloaterView& floater, const ages_water_floater_state& state,
                  double time, float dt, const ShapeWater& props, const HullLookup& hulls, const Sampler& water,
                  ages_water_floater_result& out);

// ---- surface tiles ----------------------------------------------------------

// A body's footprint for the tile quadtree, in wave-plane coordinates relative
// to the surface center.
struct Footprint {
    int32_t type;
    int32_t priority;
    uint32_t body_index;
    const float* points;   // x, y pairs: outline (lake, ocean) or centreline (river)
    const float* widths;   // river: full width per point; else null
    uint32_t point_count;
    float min_height, max_height; // including waves
    float surface_height;
};

struct Allocator {
    void* user;
    void* (*alloc)(void* user, uint64_t size, uint64_t align);
    void (*free)(void* user, void* ptr);
};

struct SurfaceTree; // opaque, owned by epic/

// epic provides. surface_tree_build returns nullptr on allocation failure.
// The footprint arrays are valid only during the call: the tree copies what it keeps.
SurfaceTree* surface_tree_build(const Allocator& memory, const Frame& frame, const ages_water_surface_desc& desc,
                                const Footprint* footprints, uint32_t count);
void surface_tree_destroy(SurfaceTree* tree);
// Writes up to `capacity` tiles; returns the number needed.
uint32_t surface_tree_select(const SurfaceTree& tree, const Frame& frame, const ages_water_select_params& params,
                             ages_water_tile* out, uint32_t capacity);

} // namespace water
} // namespace ages

#endif // AGES_WATER_CORE_H
