// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// seam.hpp - the internal interface between the query half (Track A: plugin
// glue, worlds, entities, queries) and the perception half (Track B) of the
// envq library. Lead-owned: changes go to the lead as an exact diff.
//
// Internal C++ only: nothing here crosses the C ABI. A implements the world_*
// functions; B implements the perception_* functions. A's plugin glue resolves
// the context and world handle, validates pointers and counts, then forwards
// the perception table entries to B's functions below (same meaning as the
// ages_envq_api entries of the same name).
#ifndef AGES_ENVQ_SEAM_HPP
#define AGES_ENVQ_SEAM_HPP

#include <stdint.h>

#include "ages/ages_envq.h"
#include "ages/core/blob.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace envq {

struct World;       // Track A (src/world.hpp)
struct Perception;  // Track B (src/perception.hpp)

// One entity as both halves read it. Pointers returned by world_entity_* stay
// valid until the next MAIN call that changes the entity table.
struct Entity {
    uint64_t id;
    ages_vec3 pos;
    uint32_t team;      // 0..255, 255 = no team
    ages_quat rot;
    ages_vec3 velocity;
    uint32_t flags;     // AGES_ENVQ_ENTITY_*
    ages_vec3 sight_offset;
    uint32_t category;
    ages_tag_set tags;
};

// ---- provided by Track A ------------------------------------------------------
Host world_host(const World& world);
// The world desc with every zero tuning field replaced by its default
// (centimetre defaults already scaled by space.meters_per_unit).
const ages_envq_world_desc& world_desc(const World& world);
uint32_t world_entity_count(const World& world);
// index < world_entity_count(). Ascending id order (deterministic iteration).
const Entity* world_entity_at(const World& world, uint32_t index);
const Entity* world_entity_find(const World& world, uint64_t id);  // nullptr if unknown
// Entities whose pos lies within `radius` of `center` (radius < 0 = all), in
// ascending id order. Returns the number found; writes at most `capacity` ids.
uint32_t world_entities_in_radius(const World& world, ages_vec3 center, float radius, uint64_t* out_ids, uint32_t capacity);
// AGES_ENVQ_ATTITUDE_* of team_a towards team_b (overrides, else the 5.9 default solver).
int32_t world_attitude(const World& world, uint32_t team_a, uint32_t team_b);
Perception* world_perception(const World& world);

// ---- provided by Track B ------------------------------------------------------
// Called by world_create / world_destroy. Returns nullptr when out of memory.
Perception* perception_create(World& world);
void perception_destroy(World& world, Perception* perception);

// The perception entries of ages_envq_api (MAIN unless noted). Handles and
// pointers are validated by A's glue except listener handles (B owns the pool).
ages_result perception_listener_create(World& world, const ages_envq_listener_desc& desc, ages_envq_listener* out_listener);
ages_result perception_listener_destroy(World& world, ages_envq_listener listener);
ages_result perception_listener_configure(World& world, ages_envq_listener listener, uint32_t team, const void* config);
ages_result perception_listeners_set_view(World& world, const ages_envq_listener_view* views, uint32_t count);
ages_result perception_listener_forget(World& world, ages_envq_listener listener, uint64_t entity);
ages_result perception_listener_known(const World& world, ages_envq_listener listener, ages_envq_perception_event* out_rows,
                                      uint32_t capacity, uint32_t* out_count);  // READ
ages_result perception_sense_events_push(World& world, const ages_envq_sense_event* events, uint32_t count);
ages_result perception_update_begin(World& world, float dt, ages_envq_los_request* out_requests, uint32_t capacity, uint32_t* out_count);
ages_result perception_update_end(World& world, const ages_envq_los_result* results, uint32_t count);
ages_result perception_events_drain(World& world, ages_envq_perception_event* out_events, uint32_t capacity, uint32_t* out_count);

// Entity table hooks, called by A after the change is applied.
void perception_entities_removed(World& world, const uint64_t* ids, uint32_t count);  // FORGOTTEN events, drop sight queries
void perception_entities_added(World& world, const uint64_t* ids, uint32_t count);    // new sight targets

// The listener whose body is `entity` (null handle if none).
ages_envq_listener perception_listener_of_body(const World& world, uint64_t entity);
// Perceived generator (5.9 UEnvQueryGenerator_PerceivedActors). Entities the
// listener knows (known != 0) or currently senses (known == 0) through `sense`
// (-1 = any), within `radius` of `center` (radius <= 0 = any), ascending id
// order, no duplicates. Returns the number found; writes at most `capacity`.
// READ: called from query_step_range, so it must not allocate or mutate.
uint32_t perception_perceived(const World& world, ages_envq_listener listener, int32_t sense, uint32_t known,
                              ages_vec3 center, float radius, uint64_t* out_ids, uint32_t capacity);
// An upper bound for perception_perceived (MAIN, for query_run's reservation).
uint32_t perception_perceived_bound(const World& world, ages_envq_listener listener);

// Hot-swap (DESIGN section 7). Save: A calls perception_save once per world,
// after that world's EENT chunk; B writes its chunks, each payload starting
// with the uint64 world handle. Load: A walks the chunks; for a chunk whose
// tag satisfies perception_chunk_tag(), A reads that leading world handle,
// resolves the World and calls perception_load_chunk with the reader just
// past it. A loads every world's EWLD and EENT before any perception chunk.
bool perception_chunk_tag(uint32_t tag);  // ELIS, ESGT, EDLY, EPEV
ages_result perception_save(const World& world, BlobWriter& out);
ages_result perception_load_chunk(World& world, const ages_state_chunk& chunk, BlobReader& in);

}  // namespace envq
}  // namespace ages

#endif
