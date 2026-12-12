// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The runtime's internal data (context, sets, worlds, characters) and the calls
// between its source files. Internal C++: the net track (src/net/) uses it too.
#ifndef AGES_MOVE_RUNTIME_HPP
#define AGES_MOVE_RUNTIME_HPP

#include <stdint.h>
#include <string.h>

#include "ages/ages_move.h"
#include "ages/core/core.hpp"

#include "src/sim/full_state.hpp"

namespace ages {
namespace move {

using ages::Array;
using ages::BlobReader;
using ages::BlobWriter;
using ages::HandlePool;
using ages::Host;

constexpr uint32_t kMaxModes = AGES_MOVE_MAX_MODES;
constexpr uint32_t kMaxCurves = AGES_MOVE_MAX_CURVES;
constexpr uint32_t kMaxSlots = AGES_MOVE_MAX_QUERIES_PER_TICK;
constexpr uint32_t kMaxPendingCommands = 1024;  // per character, all future ticks
constexpr uint32_t kMaxPendingInputs = 256;     // per character
constexpr uint32_t kDefaultRounds = 16;

// ---- movement sets --------------------------------------------------------------

struct Set {
    uint64_t id = 0;
    sim::SetView view = {};
    sim::ModeView modes[kMaxModes] = {};
    sim::CurveView curves[kMaxCurves] = {};
    Array<uint64_t> storage;  // settings structs and curve samples, 8-byte aligned
    Array<uint8_t> blob;      // the registered bytes, to tell a re-registration apart
    explicit Set(Host h) : storage(h, AGES_MEM_ASSET), blob(h, AGES_MEM_ASSET) {}
};

// ---- journal ------------------------------------------------------------------------

constexpr uint32_t kEntryFilled = 1;   // q is valid
constexpr uint32_t kEntryReal = 2;     // r answers q
constexpr uint32_t kEntryPending = 4;  // q was emitted this round

struct JournalEntry {
    ages_move_query q;
    ages_move_query_result r;
    uint32_t flags;
    uint32_t _pad0;
};

// The previous tick's answered queries, kept for PREVIOUS_TICK speculation.
struct PrevEntry {
    ages_move_query q;
    ages_move_query_result r;
};

// ---- history --------------------------------------------------------------------

// One tick of one character: what went into it and what came out.
struct HistorySlot {
    int64_t tick;             // AGES_MOVE_NO_TICK: empty
    uint32_t command_count;
    uint32_t command_capacity;
    sim::Command* commands;   // host memory, grown on MAIN
    ages_move_input input;
    sim::FullState start;     // before the tick
    ages_move_sync_state end; // after it
};

struct PendingCommand {
    int64_t tick;
    sim::Command cmd;
};
struct PendingInput {
    int64_t tick;
    ages_move_input input;
};

// ---- characters -------------------------------------------------------------------

struct World;

struct Character {
    uint64_t id = 0;
    World* world = nullptr;
    const Set* set = nullptr;
    uint64_t set_id = 0;
    ages_move_character_desc desc = {};  // capsule and gravity as in effect
    sim::FullState state;                // after the last tick
    ages_move_input input = {};          // the last tick's, repeated if none is written
    uint32_t next_id = 1;
    Array<PendingCommand> commands;
    Array<PendingInput> inputs;

    // History ring of world->desc.history_capacity slots.
    HistorySlot* history = nullptr;

    // Presentation: the last two ticks and a decaying correction offset.
    ages_vec3 prev_position = {}, last_position = {};
    ages_quat prev_orientation = {}, last_orientation = {};
    ages_vec3 correction_offset = {};  // set by prediction, decayed by present_range

    // The previous tick's journal (PREVIOUS_TICK speculation).
    PrevEntry* prev = nullptr;
    uint32_t prev_count = 0;

    // ---- the current tick (preallocated; written by step_range for one range only)
    JournalEntry* journal = nullptr;
    sim::FullState start;          // state at tick_begin
    sim::FullState staged;         // result of the final run
    sim::EventSink events;         // of the final run
    sim::Command tick_commands[AGES_MOVE_MAX_COMMANDS_PER_TICK];
    uint32_t tick_command_count = 0;
    ages_move_input tick_input = {};
    sim::Space space;
    bool final = false;            // the staged state is the tick's result
    bool budget = false;           // gave up (slots or rounds): keep the start state
    uint32_t query_count = 0;      // queries of the final run
    uint32_t emitted = 0;          // queries given to the host this tick
    uint32_t speculated = 0;       // of those, emitted after a speculated result
    uint32_t rounds = 0;           // rounds that emitted a query

    void* net = nullptr;           // owned by src/net/

    explicit Character(Host h) : commands(h, AGES_MEM_STATE), inputs(h, AGES_MEM_STATE) {}
};

// Tick-start capsule of one character, for character-vs-character sweeps.
struct BodyCapsule {
    ages_vec3 position;
    float radius;
    ages_vec3 axis;  // unit
    float half_height;
};

struct BodyHistory {
    int64_t tick = AGES_MOVE_NO_TICK;
    Array<ages_move_body_pose> poses;  // sorted by body id
    explicit BodyHistory(Host h) : poses(h, AGES_MEM_STATE) {}
};

struct PendingBody {
    int64_t tick;
    ages_move_body_pose pose;
};

// ---- worlds ------------------------------------------------------------------------

struct World {
    uint64_t id = 0;
    ages_move_world_desc desc = {};
    ages::TagTable tags;
    ages_move_query_provider provider = {};
    Array<Character*> characters;  // creation order (the dense order)

    Array<ages_move_body_pose> bodies;  // latest known pose per body, sorted by id
    Array<PendingBody> pending_bodies;  // written for ticks not begun yet
    BodyHistory** body_history = nullptr;  // history_capacity entries

    int64_t next_tick = 0;
    int64_t last_tick = AGES_MOVE_NO_TICK;
    int64_t resim_next = AGES_MOVE_NO_TICK;  // the next tick to re-simulate, or none
    int64_t resim_end = AGES_MOVE_NO_TICK;   // last tick to re-simulate

    // The current tick.
    bool in_tick = false;
    bool resim = false;
    int64_t tick = 0;
    Array<Character*> active;        // the dense order at tick_begin (null once destroyed)
    Array<BodyCapsule> capsules;     // per active index, tick-start
    uint32_t round_budget = kDefaultRounds;

    ages_move_world_stats stats = {};
    void* net = nullptr;  // owned by src/net/

    explicit World(Host h)
        : tags(h), characters(h, AGES_MEM_STATE), bodies(h, AGES_MEM_STATE), pending_bodies(h, AGES_MEM_STATE),
          active(h, AGES_MEM_STATE), capsules(h, AGES_MEM_STATE)
    {
    }
};

// The simulation entry. A context member so that a test can put a hostile one
// in its place; always sim::tick otherwise.
using SimulateFn = void (*)(const sim::SimTickArgs&, sim::FullState&, sim::QueryHook&, sim::EventSink&);

}  // namespace move
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages_space space;
    ages::HandlePool world_pool;
    ages::Array<ages::move::World*> worlds;  // by pool index
    ages::HandlePool character_pool;
    ages::Array<ages::move::Character*> characters;  // by pool index
    ages::Array<ages::move::Set*> sets;              // sorted by id
    ages::move::SimulateFn simulate = ages::move::sim::tick;

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), space(h.space()), world_pool(h, AGES_MOVE_MAX_WORLDS), worlds(h), character_pool(h),
          characters(h), sets(h)
    {
    }

    ages::move::World* world(uint64_t id) const
    {
        return world_pool.valid(id) ? worlds[ages::HandlePool::index(id)] : nullptr;
    }
    ages::move::Character* character(uint64_t id) const
    {
        return character_pool.valid(id) ? characters[ages::HandlePool::index(id)] : nullptr;
    }
    uint32_t set_lower_bound(uint64_t id) const
    {
        uint32_t lo = 0, hi = sets.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (sets[mid]->id < id) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }
    ages::move::Set* set(uint64_t id) const
    {
        const uint32_t i = set_lower_bound(id);
        return i < sets.size() && sets[i]->id == id ? sets[i] : nullptr;
    }
};

namespace ages {
namespace move {

// ---- assets.cpp
ages_result settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out);
ages_result set_cook(ages_plugin_ctx* ctx, const ages_move_set_desc* desc, const ages_writer* out);
ages_result asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob);
ages_result asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id);
void sets_clear(ages_plugin_ctx* ctx);

// ---- world.cpp
World* world_new(ages_plugin_ctx* ctx, const ages_move_world_desc& desc);  // not in the pool
Character* character_new(ages_plugin_ctx* ctx, World& w);                  // not in the pool or world
void world_delete(ages_plugin_ctx* ctx, World* w);
void character_delete(ages_plugin_ctx* ctx, Character* c);
void clear_all(ages_plugin_ctx* ctx);  // every world and character
bool world_desc_valid(const ages_move_world_desc& d);
bool character_desc_valid(const ages_move_character_desc& d);
ages_result world_create(ages_plugin_ctx* ctx, const ages_move_world_desc* desc, ages_move_world* out);
ages_result world_destroy(ages_plugin_ctx* ctx, ages_move_world world);
ages_result tags_define(ages_plugin_ctx* ctx, ages_move_world world, const uint32_t* pairs, uint32_t count);
ages_result world_set_query_provider(ages_plugin_ctx* ctx, ages_move_world world,
                                     const ages_move_query_provider* provider);
ages_result world_stats(ages_plugin_ctx* ctx, ages_move_world world, ages_move_world_stats* out);
ages_result character_create(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_character_desc* desc,
                             ages_move_character* out);
ages_result character_destroy(ages_plugin_ctx* ctx, ages_move_character character);
ages_result character_set_capsule(ages_plugin_ctx* ctx, ages_move_character character, ages_move_capsule capsule);
ages_result character_set_state(ages_plugin_ctx* ctx, ages_move_character character,
                                const ages_move_sync_state* state);
ages_result characters_list(ages_plugin_ctx* ctx, ages_move_world world, ages_move_character* out, uint32_t capacity,
                            uint32_t* out_count);
ages_result character_tags(ages_plugin_ctx* ctx, ages_move_character character, uint32_t* out_ids, uint32_t capacity,
                           uint32_t* out_count);

// ---- input.cpp
ages_result inputs_write(ages_plugin_ctx* ctx, const ages_move_input_write* inputs, uint32_t count);
ages_result commands_queue(ages_plugin_ctx* ctx, const ages_move_command* commands, uint32_t count,
                           uint32_t* out_ids);
ages_result bodies_write(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, const ages_move_body_pose* poses,
                         uint32_t count);
bool input_valid(const ages_move_input& in);
bool body_pose_valid(const ages_move_body_pose& p);
bool command_valid(const Set& set, const sim::Command& cmd);  // params, ids, modes, curves

// ---- tick.cpp
ages_result tick_begin(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick, uint32_t flags,
                       uint32_t* out_count);
ages_result step_range(ages_plugin_ctx* ctx, const ages_move_step_packet* packet, uint32_t begin, uint32_t end,
                       uint32_t* out_count);
ages_result resolve_range(ages_plugin_ctx* ctx, const ages_move_resolve_packet* packet, uint32_t begin, uint32_t end);
ages_result tick_end(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* events, uint32_t* out_count);

// ---- output.cpp
ages_result sync_states(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* out);
ages_result history_read(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, ages_move_sync_state* out);
ages_result body_pose_at(ages_plugin_ctx* ctx, ages_move_world world, uint64_t body, int64_t tick,
                         ages_move_body_pose* out);
ages_result present_range(ages_plugin_ctx* ctx, const ages_move_present_packet* packet, uint32_t begin, uint32_t end);
void reset_presentation(Character& c);  // snap to the current state

// Shared helpers.
void sync_of(const sim::FullState& state, ages_move_sync_state& out);  // zero-filled first
sim::Space space_of(const ages_plugin_ctx& ctx, const Character& c);
// Restores every character with history for `tick` to its start state and puts
// the world into re-simulation from it (resim_begin's core; src/net/ calls it).
ages_result rewind(ages_plugin_ctx* ctx, World& w, int64_t tick);
HistorySlot* history_find(const Character& c, int64_t tick);

// ---- collide.cpp
// Adds hits against other characters' tick-start capsules to a real result.
void merge_characters(const World& w, uint32_t self_index, const ages_move_query& q, ages_move_query_result& r,
                      const sim::Space& space);

// ---- state.cpp
ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace move
}  // namespace ages

#endif
