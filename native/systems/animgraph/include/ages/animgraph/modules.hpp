// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The line between the two native tracks of ages_animgraph
// (docs/systems/animgraph/tracks/). Internal C++: never crosses the ABI, and the
// binding generator does not read it (only include/ages/*.h).
//
//   Track A (core)  owns instances, parameters, the graph, state machines, all
//                   pose sampling and blending, events and root motion of clips,
//                   state save/load, and the plugin table.
//   Track B (this interface's other side) owns blend spaces, montages and sync
//                   groups. B never touches poses: it says WHICH clips play, at
//                   what time and weight, and A samples and blends them.
//
// B declares nothing here that depends on derived code; the implementations live
// in native/systems/animgraph/epic/ (ported) and src/ (cook, validate).
//
// Every struct that is part of instance state is plain data with explicit
// padding, so state save is a copy and a round trip is byte-identical. Always
// value-initialise them.
#ifndef AGES_ANIMGRAPH_MODULES_HPP
#define AGES_ANIMGRAPH_MODULES_HPP

#include <stdint.h>

#include "ages/ages_animgraph.h"
#include "ages/animcore/registry.hpp"

namespace ages {
namespace animgraph {

// ---- shared -----------------------------------------------------------------

// One clip contributing to a pose this frame. The playhead went from clip time
// t0 to t1, wrapping `loops` times (animcore/clip.hpp). A samples the pose at
// t1, takes root motion and events from (t0, t1, loops).
struct ClipSample {
    ages_asset_id clip;
    float t0;
    float t1;
    int32_t loops;
    float weight;  // 0..1; weights of one source sum to 1 unless stated
    uint32_t flags;  // kClipSample*
    uint32_t _pad0;
};
constexpr uint32_t kClipSampleLoop = 1;       // wrap when sampling
constexpr uint32_t kClipSampleIncludeT0 = 2;  // first frame: events at t0 fire
static_assert(sizeof(ClipSample) == 32, "ClipSample");

// Where graph events go. push() counts past `capacity` so overflow is visible.
struct EventSink {
    ages_anim_event* out;  // may be null
    uint32_t capacity;
    uint32_t count;
    uint64_t user_data;

    void push(ages_asset_id asset, uint32_t name_id, int32_t kind, int32_t phase, float time,
              float weight, uint32_t layer)
    {
        if (out && count < capacity) {
            ages_anim_event& e = out[count];
            e.user_data = user_data;
            e.clip = asset;
            e.name_id = name_id;
            e.kind = kind;
            e.phase = phase;
            e.time = time;
            e.weight = weight;
            e.layer = layer;
        }
        ++count;
    }
};

// Adds blend profiles, blend spaces and montages to the registry (validators).
// Call once at init, before any register. A adds the graph kind itself.
bool add_asset_kinds(anim::Registry& registry);

// Call after a B asset was added. Parses it once and keeps the view with
// Registry::attach: anim::asset_check hashes the whole blob, so no function
// below may re-open a blob on a per-frame path. False when out of memory.
bool prepare_asset(Host host, anim::Registry& registry, ages_asset_id asset);

// Content hash of the skeleton a registered B asset was cooked for, 0 if unknown.
uint64_t asset_skeleton_hash(const anim::Registry& registry, ages_asset_id asset);

// Content references of a registered B asset, so the plugin can refuse to
// unregister what is in use. Writes up to `capacity` ids, returns the total.
uint32_t asset_references(const anim::Registry& registry, ages_asset_id asset, ages_asset_id* out,
                          uint32_t capacity);

// ---- blend profiles ---------------------------------------------------------

ages_result blend_profile_cook(Host host, const anim::Registry& registry,
                               ages_asset_id skeleton, const ages_blend_profile_desc& desc,
                               const ages_writer* out);

// The per-bone alpha of a transition or blend list at global alpha `alpha` (0..1).
// Writes [bone_count]; profile 0 writes `alpha` everywhere.
void blend_profile_alphas(const anim::Registry& registry, ages_asset_id profile, float alpha,
                          uint32_t bone_count, float* out);

// ---- blend spaces -----------------------------------------------------------

constexpr uint32_t kMaxBlendSpaceActive = 8;  // samples with weight at once

struct BlendSpaceState {
    float x, y;                    // smoothed input
    float velocity_x, velocity_y;  // smoother state
    float normalized_time;         // 0..1 of the weighted length
    uint32_t count;                // active samples
    ages_blend_weight active[kMaxBlendSpaceActive];
    uint32_t initialized;          // 0: snap to the input on the next update
    uint32_t _pad0;
};
static_assert(sizeof(BlendSpaceState) == 96, "BlendSpaceState");

ages_result blend_space_cook(Host host, const anim::Registry& registry,
                             ages_asset_id skeleton, const ages_blend_space_desc& desc,
                             const ages_writer* out);

// Unsmoothed weights at (x, y); returns how many there are in total.
uint32_t blend_space_weights(const anim::Registry& registry, ages_asset_id space, float x, float y,
                             ages_blend_weight* out, uint32_t capacity);

// Smooths the input toward (x, y) and recomputes the active samples. Returns the
// weighted length in seconds (at rate 1), 0 if the asset is missing.
float blend_space_update(const anim::Registry& registry, ages_asset_id space, float x, float y,
                         float dt, BlendSpaceState* state);

// The clips of the active samples for a normalized playhead move
// (time0 -> time1, wrapping `loops`). Returns the number written (<= capacity).
uint32_t blend_space_clips(const anim::Registry& registry, ages_asset_id space,
                           const BlendSpaceState& state, float time0, float time1, int32_t loops,
                           ClipSample* out, uint32_t capacity);

bool blend_space_is_aim_offset(const anim::Registry& registry, ages_asset_id space);

// ---- montages ---------------------------------------------------------------

ages_result montage_cook(Host host, const anim::Registry& registry, ages_asset_id skeleton,
                         const ages_montage_desc& desc, const ages_writer* out);
ages_result montage_query(const anim::Registry& registry, ages_asset_id montage,
                          ages_montage_info* out);

constexpr uint32_t kMontageActive = 1;
constexpr uint32_t kMontagePaused = 2;
constexpr uint32_t kMontageStopping = 4;     // blending out
constexpr uint32_t kMontageInterrupted = 8;  // stopped or replaced, not ended
constexpr uint32_t kMontageStarted = 16;     // STARTED event already sent

struct Montage {
    ages_asset_id montage;
    float position;   // seconds in montage time
    float previous;   // position before this frame's advance
    float rate;
    float weight;     // eased blend weight this frame
    float alpha;      // linear blend progress 0..1
    float start_weight;
    float blend_time; // length of the running blend
    int32_t ease;     // AGES_EASE_*
    uint32_t section; // index
    uint32_t flags;   // kMontage*
    int8_t next[AGES_ANIMGRAPH_MAX_SECTIONS];  // runtime section links, -1 = end
};
static_assert(sizeof(Montage) == 112, "Montage");

struct MontageSet {
    uint32_t count;  // live entries, oldest first
    uint32_t _pad0;
    Montage items[AGES_ANIMGRAPH_MAX_MONTAGES];
};

// MAIN. Applies one command (docs: AGES_MONTAGE_CMD_*). PLAY stops montages of
// the same group. Events caused here are sent by the next montage_advance.
ages_result montage_command(const anim::Registry& registry,
                            const ages_animgraph_montage_cmd& cmd, MontageSet* set);

// Advances every montage by dt: sections, loops, auto blend-out, weights.
// Sends STARTED / BLENDING_OUT / ENDED / INTERRUPTED and the montage's own
// events, then drops finished entries.
void montage_advance(const anim::Registry& registry, MontageSet* set, float dt, EventSink* events);

// What one slot plays this frame. Clips are written with weights already
// multiplied by their montage's weight; *source_weight is what is left for the
// slot node's input (0..1). Returns the number written.
uint32_t montage_slot_clips(const anim::Registry& registry, const MontageSet& set,
                            uint32_t slot_name_id, ClipSample* out, uint32_t capacity,
                            float* source_weight);

// Debug readback of one live montage (section indices become name ids).
ages_animgraph_montage_state montage_state(const anim::Registry& registry, const Montage& montage);

bool montage_slot_active(const anim::Registry& registry, const MontageSet& set,
                         uint32_t slot_name_id);

// Root motion of montages with AGES_MONTAGE_ROOT_MOTION this frame. Returns the
// total weight of those montages; clips as for montage_slot_clips.
float montage_root_clips(const anim::Registry& registry, const MontageSet& set, ClipSample* out,
                         uint32_t capacity, uint32_t* out_count);

// ---- sync groups ------------------------------------------------------------

// One player in a sync group this frame. A fills everything but the outputs,
// B writes time0/time1/loops. Times are in the player's own units: seconds for
// clips, normalized for blend spaces (length 1, markers from `marker_clip`).
struct SyncPlayer {
    uint32_t group;            // name id, never 0
    uint32_t role;             // AGES_AG_SYNC_*
    float weight;
    float length;              // > 0
    float rate;                // length units per second
    float time;                // current playhead
    uint32_t looping;
    uint32_t key;              // stable per player (node index): tie break, leader memory
    ages_asset_id marker_clip; // clip whose sync markers describe the player
    float time0, time1;        // out
    int32_t loops;             // out
    uint32_t _pad0;
};

struct SyncGroup {
    uint32_t group;       // name id, 0 = unused slot
    uint32_t leader_key;  // last leader
    uint32_t previous_marker;  // name id, 0 = none
    uint32_t next_marker;
    float marker_alpha;        // position between them, or normalized time
    uint32_t _pad0;
};
static_assert(sizeof(SyncGroup) == 24, "SyncGroup");

// Elects each group's leader, advances it by dt, and places followers by marker
// position (normalized time when either side has no matching markers).
// `players` may be reordered. groups: [AGES_ANIMGRAPH_MAX_SYNC_GROUPS].
void sync_tick(const anim::Registry& registry, SyncPlayer* players, uint32_t player_count,
               SyncGroup* groups, float dt);

}  // namespace animgraph
}  // namespace ages

#endif
