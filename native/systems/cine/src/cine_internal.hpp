// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal types of the "cine" library. cine_plugin.cpp holds the table,
// cine_asset.cpp cooks and validates blobs, cine_link.cpp flattens them,
// cine_player.cpp advances players, cine_eval.cpp evaluates them and
// cine_state.cpp saves them. The ported maths is behind ages/epic/ages_cine_epic.h.
#ifndef AGES_CINE_INTERNAL_HPP
#define AGES_CINE_INTERNAL_HPP

#include <math.h>
#include <string.h>

#include "ages/ages_cine.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_cine_epic.h"

namespace ages {
namespace cine {

constexpr uint32_t kSlotWords = AGES_CINE_MAX_SLOTS / 64u;
constexpr uint32_t kMaxOverrides = 32;  // override sections per slot component
constexpr uint32_t kMaxEvents = 256;    // events and triggers per player per advance

// ---- bit sets over slots ------------------------------------------------------
inline uint32_t words_for(uint32_t bits) { return (bits + 63u) / 64u; }
inline bool bit_get(const uint64_t* w, uint32_t i) { return (w[i / 64u] >> (i % 64u)) & 1u; }
inline void bit_set(uint64_t* w, uint32_t i, bool v)
{
    const uint64_t m = uint64_t(1) << (i % 64u);
    w[i / 64u] = v ? (w[i / 64u] | m) : (w[i / 64u] & ~m);
}

inline bool finite_d(double v) { return v - v == 0.0; }

// ---- cooked blob --------------------------------------------------------------
// ages_asset_header, BlobHead, then the nine arrays in AssetArray order. Every
// element size is a multiple of 8, so the arrays are aligned without padding.
enum AssetArray : uint32_t {
    kBindings, kTracks, kSections, kChannels, kKeys, kEventKeys, kClips, kSubs, kOverrides, kArrayCount
};

struct BlobHead {
    ages_cine_rate tick_rate;
    ages_cine_rate display_rate;
    int32_t start_tick;
    int32_t end_tick;
    uint32_t count[kArrayCount];
    uint32_t reserved;
};
static_assert(sizeof(BlobHead) == 64, "blob layout");

struct AssetView {
    const BlobHead* head;
    const ages_cine_binding_desc* bindings;
    const ages_cine_track_desc* tracks;
    const ages_cine_section_desc* sections;
    const ages_cine_channel_desc* channels;
    const ages_cine_key* keys;
    const ages_cine_event_key* event_keys;
    const ages_cine_clip_desc* clips;
    const ages_cine_sub_desc* subs;
    const ages_cine_override_desc* overrides;
    uint32_t count(AssetArray a) const { return head->count[a]; }
};

struct Linked;

struct Asset {
    ages_asset_id id;
    uint8_t* blob;  // owned, 8-byte aligned
    uint64_t size;
    uint64_t content_hash;
    AssetView view;
    Linked* linked;    // null until linked
    uint32_t players;  // players using this asset
};

// ---- linked form --------------------------------------------------------------
// One use of a sub-sequence: the path from the root to it is the parent chain.
struct Level {
    ages_cine_epic_transform transform;
    const Asset* outer;  // asset that holds the sequence section
    uint32_t section;    // index of that section in `outer`
    uint32_t track;      // index of its track in `outer`
    int32_t parent;      // level index, -1 = the root
    uint32_t depth;      // 1 for a direct sub-sequence
};

struct FlatSection {
    const Asset* asset;
    uint32_t track;
    uint32_t section;
    int32_t level;    // -1 = root
    int32_t slot;     // -1 for event and trigger sections
    int32_t binding;  // linked binding, -1 for master tracks
    int32_t camera;   // camera cut: linked binding of the camera, else -1
    int32_t bias;

    const ages_cine_track_desc& track_desc() const { return asset->view.tracks[track]; }
    const ages_cine_section_desc& section_desc() const { return asset->view.sections[section]; }
};

struct SlotRange {
    uint32_t first;  // into Linked::slot_sections
    uint32_t count;
};

struct Linked {
    explicit Linked(Host host)
        : bindings(host), levels(host), sections(host), slots(host), ranges(host), slot_sections(host),
          event_sections(host), deps(host)
    {
    }
    Array<ages_cine_binding_desc> bindings;
    Array<Level> levels;
    Array<FlatSection> sections;
    Array<ages_cine_slot_desc> slots;
    Array<SlotRange> ranges;          // per slot
    Array<uint32_t> slot_sections;    // flat indices in blend order
    Array<uint32_t> event_sections;   // flat indices of event and trigger sections
    Array<const Asset*> deps;         // sub-sequence assets used
    uint32_t value_count = 0;
    uint32_t sample_count = 0;
};

// ---- players ------------------------------------------------------------------
constexpr uint32_t kPendingStop = 1u;    // release held slots on the next advance
constexpr uint32_t kPendingStart = 2u;   // include the start tick in the next sweep
constexpr uint32_t kPendingMove = 4u;    // set_time moved the player from move_from
constexpr uint32_t kPendingScrub = 8u;   // ... and events may fire for the move

struct Player {
    explicit Player(Host host) : held(host), restore(host), has_initial(host), initial(host) {}

    ages_asset_id asset = 0;
    Asset* linked_asset = nullptr;  // not saved; resolved on demand
    double time = 0.0;              // root ticks
    double move_from = 0.0;
    float rate = 1.0f;
    int32_t status = AGES_CINE_STATUS_STOPPED;
    int32_t loop_mode = AGES_CINE_LOOP_NONE;
    int32_t loops_left = 0;
    int32_t loop_index = 0;
    uint32_t flags = 0;
    int32_t finish = AGES_CINE_FINISH_RESTORE;
    uint64_t user_data = 0;
    uint32_t pending = 0;
    uint32_t preview = 0;  // a stopped player that set_time made visible
    uint32_t active_sections = 0;
    Array<uint64_t> held;         // slots whose original value the host holds
    Array<uint64_t> restore;      // of those, restore when they end
    Array<uint64_t> has_initial;  // slots answered by player_set_initial
    Array<double> initial;        // value_count doubles

    bool evaluates() const { return status != AGES_CINE_STATUS_STOPPED || preview != 0; }
};

}  // namespace cine
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h), assets(h), players(h), player_data(h) {}
    ages::Host host;
    ages::Array<ages::cine::Asset*> assets;  // sorted by id
    ages::HandlePool players;
    ages::Array<ages::cine::Player*> player_data;  // by handle index
};

namespace ages {
namespace cine {

// ---- cine_asset.cpp ---------------------------------------------------------------
ages_result sequence_cook(ages_plugin_ctx* ctx, const ages_cine_sequence_desc* desc, void* out, uint64_t capacity,
                          uint64_t* out_size);
ages_result asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size);
ages_result asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id);
Asset* find_asset(const ages_plugin_ctx* ctx, ages_asset_id id);
void destroy_asset(ages_plugin_ctx* ctx, Asset* asset);

// ---- cine_link.cpp ------------------------------------------------------------------
ages_result ensure_linked(ages_plugin_ctx* ctx, Asset* asset);
void drop_link(ages_plugin_ctx* ctx, Asset* asset);
ages_result asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_asset_info* out);
ages_result asset_slots(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_slot_desc* out, uint32_t capacity,
                        uint32_t* out_count);
ages_result asset_bindings(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_binding_desc* out, uint32_t capacity,
                           uint32_t* out_count);

// ---- cine_player.cpp ----------------------------------------------------------------
Player* find_player(const ages_plugin_ctx* ctx, ages_cine_player id);
void destroy_player(ages_plugin_ctx* ctx, uint32_t index);
// Resolve and link the player's asset and size its arrays. Null if it cannot.
const Linked* player_linked(ages_plugin_ctx* ctx, Player* p);
ages_result player_create(ages_plugin_ctx* ctx, const ages_cine_player_desc* desc, ages_cine_player* out);
ages_result player_destroy(ages_plugin_ctx* ctx, ages_cine_player player);
ages_result player_play(ages_plugin_ctx* ctx, ages_cine_player player, const ages_cine_play_params* params);
ages_result player_pause(ages_plugin_ctx* ctx, ages_cine_player player);
ages_result player_stop(ages_plugin_ctx* ctx, ages_cine_player player);
ages_result player_set_time(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_time time, int32_t mode);
ages_result player_set_initial(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot, const double* values,
                               uint32_t count);
ages_result player_get_initial(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot, double* out_values,
                               uint32_t count);
ages_result advance(ages_plugin_ctx* ctx, double dt_seconds, ages_cine_record* out, uint32_t capacity,
                    uint32_t* out_count);
ages_result player_info(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_player_info* out);

// ---- cine_eval.cpp --------------------------------------------------------------------
// Whether flat section `f` covers root time `time`; its local time and the ease
// weight of the sequence sections around it.
bool section_time(const Linked& linked, const FlatSection& f, double time, double* out_local, float* out_chain_weight);
// Blend one VALUE slot at `time`. Returns false when no section contributes.
bool evaluate_value_slot(const Linked& linked, const Player& p, uint32_t slot, double time, double* out_values);
double ticks_per_second(ages_cine_rate rate);
ages_result evaluate(ages_plugin_ctx* ctx, const ages_cine_eval_batch* batch, uint32_t begin, uint32_t end);
ages_result player_sections(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_section_state* out,
                            uint32_t capacity, uint32_t* out_count);

// ---- cine_state.cpp -------------------------------------------------------------------
ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace cine
}  // namespace ages

#endif
