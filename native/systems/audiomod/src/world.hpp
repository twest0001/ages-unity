// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Banks and worlds (Track A). The *State structs are written to the state blob
// as they are, so they have no implicit padding.
#ifndef AGES_AM_WORLD_HPP
#define AGES_AM_WORLD_HPP

#include <stdint.h>

#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "epic/mod/generators.hpp"
#include "epic/mod/mix_value.hpp"
#include "src/am_internal.hpp"
#include "src/ambience_state.hpp"
#include "src/zone_state.hpp"

namespace ages {
namespace am {

constexpr uint32_t kNone = 0xFFFFFFFFu;

struct Bank {
    uint32_t id = 0;
    Array<ages_am_parameter> parameters;
    Array<ages_am_bus> buses;
    Array<uint32_t> bus_generators;
    Array<ages_am_generator> generators;
    Array<ages_am_patch> patches;
    Array<ages_am_patch_input> patch_inputs;
    Array<ages_am_mix> mixes;
    Array<ages_am_stage> stages;
    Array<ages_am_curve_key> curve_keys;
    Array<ages_am_layer> layers;
    Array<ages_am_palette_entry> palette_entries;
    Array<ages_am_palette> palettes;
};

struct Banks {
    Bank* items[AGES_AM_MAX_BANKS];
};

struct BusState {
    uint32_t id;
    float mix_value; /* NaN = no mix this update */
    float generator_value;
    float value;
};
static_assert(sizeof(BusState) == 16, "state layout");

struct GeneratorRecord {
    uint32_t id;
    uint32_t _pad0;
    uint64_t analyzer; /* follower binding; 0 = none */
    GeneratorState state;
};
static_assert(sizeof(GeneratorRecord) == 72, "state layout");

struct PatchState {
    uint32_t id;
    float value;
    float sample_hold;
    uint32_t initialized;
};
static_assert(sizeof(PatchState) == 16, "state layout");

struct StageState {
    uint32_t bus_id;
    uint32_t bus_index; /* into the bank's buses; kNone if the bus is gone */
    MixValue value;
};
static_assert(sizeof(StageState) == 40, "state layout");

constexpr int32_t kMixEnabled = 0;
constexpr int32_t kMixStopping = 1;
constexpr uint32_t kMixIsBusOverride = 1u; /* mix_id is then a bus id */

struct MixState {
    uint32_t mix_id;
    int32_t status;
    uint32_t flags;
    uint32_t stage_count;
    double time_left;
    double duration; /* < 0 = until deactivated */
    StageState stages[AGES_AM_MAX_STAGES_PER_MIX];
};
constexpr uint32_t kMixHeaderBytes = 32;
static_assert(sizeof(MixState) == kMixHeaderBytes + 40 * AGES_AM_MAX_STAGES_PER_MIX, "state layout");

/* Bank mixes plus one override per bus: the most instances a world holds. */
constexpr uint32_t kMaxMixInstances = AGES_AM_MAX_MIXES + AGES_AM_MAX_BUSES;

/* buses, generators and patches are parallel to the bank's arrays (world_sync). */
struct World {
    uint32_t bank_id = 0;
    uint32_t seed = 0;
    Array<BusState> buses;
    Array<GeneratorRecord> generators;
    Array<PatchState> patches;
    Array<MixState> mixes;
    Array<ZoneRecord> zones; /* sorted by id */
    ListenerZones listener;
    AmbienceState ambience;
};

struct Worlds {
    HandlePool pool;
    World* items[AGES_AM_MAX_WORLDS] = {};
};

Bank* bank_find(const ages_plugin_ctx* ctx, uint32_t bank_id);
void bank_destroy(const ages_plugin_ctx* ctx, Bank* bank);
World* world_find(const ages_plugin_ctx* ctx, ages_am_world world);

/* The parallel arrays of a World, built before they replace the live ones. */
struct WorldArrays {
    Array<BusState> buses;
    Array<GeneratorRecord> generators;
    Array<PatchState> patches;
};

/* Build the arrays for `bank`, keeping the state of ids that are in both. False
 * when out of memory; `world` is not touched. */
bool world_prepare(const ages_plugin_ctx* ctx, const Bank& bank, const World& world, WorldArrays& out);
void world_commit(World& world, WorldArrays& arrays); /* cannot fail */

/* Prepare and commit: after a world was created or state was loaded. */
bool world_sync(const ages_plugin_ctx* ctx, const Bank& bank, World& world);

/* Free every world; banks stay registered. */
void worlds_clear(ages_plugin_ctx* ctx);

namespace api {

ages_result AGES_CALL bank_register(ages_plugin_ctx* ctx, uint32_t bank_id, const ages_am_bank_desc* desc);
ages_result AGES_CALL bank_unregister(ages_plugin_ctx* ctx, uint32_t bank_id);
ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_am_world_desc* desc, ages_am_world* out_world);
ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_am_world world);
ages_result AGES_CALL world_update(ages_plugin_ctx* ctx, ages_am_world world, double dt);
ages_result AGES_CALL mix_activate(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id);
ages_result AGES_CALL mix_deactivate(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id);
ages_result AGES_CALL mix_set_stages(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id,
                                     const ages_am_stage* stages, uint32_t count, float fade_time);
ages_result AGES_CALL bus_set_value(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id, float value,
                                    float fade_time);
ages_result AGES_CALL bus_clear_value(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id, float fade_time);
ages_result AGES_CALL generator_retrigger(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id);
ages_result AGES_CALL follower_bind(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id,
                                    ages_am_analyzer analyzer);
ages_result AGES_CALL values_read(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_value_ref* refs,
                                  uint32_t count, ages_am_value* out_values);

ages_result AGES_CALL zone_set(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_zone* zone);
ages_result AGES_CALL zone_remove(ages_plugin_ctx* ctx, ages_am_world world, uint32_t zone_id);
ages_result AGES_CALL listener_update(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* position, double dt,
                                      ages_am_listener_state* out_state);
ages_result AGES_CALL zones_sources(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* positions,
                                    ages_am_source_state* states, uint32_t begin, uint32_t end);

ages_result AGES_CALL palette_start(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id);
ages_result AGES_CALL palette_stop(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id);
ages_result AGES_CALL points_set(ages_plugin_ctx* ctx, ages_am_world world, uint32_t tag, const ages_vec3* positions,
                                 uint32_t count);
ages_result AGES_CALL ambience_update(ages_plugin_ctx* ctx, ages_am_world world, double dt,
                                      const ages_am_listener* listener, ages_am_command* out_commands,
                                      uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL voice_ended(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id);
ages_result AGES_CALL voice_moved(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id,
                                  const ages_vec3* position);

}  // namespace api
}  // namespace am
}  // namespace ages

#endif
