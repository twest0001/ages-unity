// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Private types of the "hair" plugin. Simulation space is the instance's
// rotation frame with its origin at the instance position, in centimetres
// (the unit of the ported kernels).
#ifndef AGES_HAIR_INTERNAL_HPP
#define AGES_HAIR_INTERNAL_HPP

#include "ages/ages_hair.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_hair_epic.h"
#include "src/hair_cook.h"
#include "src/hair_math.hpp"

namespace ages {
namespace hair {

constexpr uint32_t kMaxNodes = AGES_HAIR_MAX_POINTS_PER_GUIDE + 1u;

struct Asset {
    ages_asset_id     id;
    uint32_t          kind;    // AGES_ASSET_HAIR_*
    uint32_t          users;   // instances linked to it
    void*             memory;  // 16-byte aligned copy of the blob
    uint64_t          size;
    hair_groom_view   groom;   // when kind is a groom
    hair_binding_view binding; // when kind is a binding
};

// One guide's rigid motion from groom space (cm) to the skinned root.
struct RootDelta {
    ages_quat rot;
    ages_vec3 pos;
};

struct Instance {
    explicit Instance(Host host)
        : rest(host), position(host), previous(host), velocity(host), offset_prev(host), offset_cur(host),
          rest_length1(host), rest_direction(host), mass(host),
          inv_mass(host), root_prev(host), root_frame(host), contacts(host)
    {
    }

    uint64_t         id = AGES_NULL_ID;
    ages_asset_id    groom_id = 0, binding_id = 0;
    uint64_t         groom_hash = 0;
    ages_hair_params params = {};
    uint32_t         guide_count = 0, points = 0, nodes = 0; // nodes = points + 1
    uint32_t         curve_count = 0, point_count = 0, unique_vertices = 0;
    bool             linked = false;      // assets found, rest data built
    bool             initialised = false; // state arrays hold a simulation
    bool             in_frame = false;

    // State (guide_count * nodes unless noted), simulation space.
    Array<ages_vec3> rest;      // groom space, groom units (derived)
    Array<ages_vec3> position, previous, velocity, offset_prev, offset_cur;
    // Derived rest data, groom units (lengths) and groom space (directions).
    Array<float>     rest_length1; // edge (i-1, i); the bend and twist spans arrive with M3
    Array<ages_vec3> rest_direction;
    Array<float>     mass, inv_mass;  // rebuilt when params or scale change
    Array<RootDelta> root_prev;       // [guide_count]
    Array<ages_quat> root_frame;      // [guide_count] rest frame of edge (0,1)
    Array<uint32_t>  contacts;        // [guide_count] contacts in the last frame

    double         accumulator = 0.0;
    uint32_t       steps_last_frame = 0;
    bool           has_last_transform = false;
    ages_transform last_transform = {};
    ages_vec3      last_linear = {}, last_angular = {}; // world, host units/s and rad/s
};

struct LocalCollider { // simulation space, cm
    int32_t   type;
    float     radius;
    ages_vec3 a, b;
    ages_quat rot;
    ages_vec3 linear_velocity, angular_velocity;
};

struct FrameEntry {
    Instance*                   instance;
    ages_hair_frame_input       input;
    uint32_t                    first_item;
    uint32_t                    steps;
    float                       h, alpha;
    bool                        reset, simulate;
    float                       unit_to_cm; // instance units -> cm
    ages_vec3                   gravity, air_velocity; // cm/s^2, cm/s
    ages_hair_epic_local_motion motion;
    uint32_t                    first_collider, collider_count;
};

float curve_sample(const float* samples, float u);

// hair_params.cpp: clamps to the valid ranges. INVALID_ARG on non-finite input or
// an unknown solver, VERSION, or UNSUPPORTED for the rod solver (M3).
ages_result accept_params(const ages_hair_params& in, ages_hair_params* out);

// hair_lod.cpp, hair_state.cpp: table entries.
ages_result AGES_CALL lod_evaluate(ages_plugin_ctx* ctx, ages_hair_instance instance, float screen_pixels,
                                   float bias, ages_hair_lod* out);
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

// hair_plugin.cpp
void destroy_instances(ages_plugin_ctx* ctx);

// hair_frame.cpp: table entries.
ages_result ensure_linked(ages_plugin_ctx* ctx, Instance& in);
ages_result AGES_CALL frame_begin(ages_plugin_ctx* ctx, const ages_hair_frame_input* inputs, uint32_t count,
                                  ages_hair_frame_info* out);
ages_result AGES_CALL simulate_range(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end);
ages_result AGES_CALL frame_end(ages_plugin_ctx* ctx, ages_hair_stats* out_stats);

// hair_instance.cpp: builds rest data from the assets; masses depend on params.
ages_result link_instance(Instance& in, const Asset& groom, const Asset* binding, float meters_per_unit);
void rebuild_masses(Instance& in, float meters_per_unit);

// hair_collide.cpp: signed distance from p to the collider surface; writes the
// outward normal, the surface point and the surface velocity there.
float collider_distance(const LocalCollider& c, ages_vec3 p, ages_vec3* out_normal, ages_vec3* out_surface,
                        ages_vec3* out_velocity);

// hair_solve.cpp: one guide, all steps of this frame. RANGE-safe.
void simulate_guide(const FrameEntry& entry, const Asset* binding, const LocalCollider* colliders, uint32_t guide);

} // namespace hair
} // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h)
        : host(h), assets(h), handles(h, AGES_HAIR_MAX_INSTANCES), instances(h), frame(h), colliders(h)
    {
    }

    ages::Host                            host;
    ages::Array<ages::hair::Asset>        assets;
    ages::HandlePool                      handles;
    ages::Array<ages::hair::Instance*>    instances; // by handle index
    ages::Array<ages::hair::FrameEntry>   frame;
    ages::Array<ages::hair::LocalCollider> colliders;
    uint32_t                              item_count = 0;
    bool                                  frame_open = false;
    uint64_t                              frame_start_ns = 0;
    uint32_t                              reset_count = 0;

    ages::hair::Asset* asset(ages_asset_id id, uint32_t kind);
    ages::hair::Instance* instance(ages_hair_instance h);
};

#endif // AGES_HAIR_INTERNAL_HPP
