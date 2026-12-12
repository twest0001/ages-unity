// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context and the entry points behind the API table.
#ifndef AGES_MUSIC_CONTEXT_HPP
#define AGES_MUSIC_CONTEXT_HPP

#include "ages/ages_music.h"
#include "ages/core/array.hpp"
#include "ages/core/hash_map.hpp"
#include "ages/core/host.hpp"
#include "epic/midi/midi_reader.hpp"
#include "src/patterns.hpp"

namespace ages {
namespace mus {

struct Bank;
struct Player;

struct Song {
    uint64_t id = 0;
    uint32_t holds = 0;          // players and queued commands using it
    uint32_t flags = 0;          // AGES_MUS_SONG_*
    int32_t length_ticks = 0;    // 0 = endless
    MidiSong midi;
};

class SongRegistry {
public:
    void init(Host host);
    void shutdown();
    ages_result add(uint64_t id, const ages_mus_song_desc& desc);
    ages_result remove(uint64_t id);
    Song* find(uint64_t id) const;  // null if unknown

private:
    Host host_;
    HashMap64 index_;
    Array<Song*> songs_;
};

ages_result song_info(const Song& song, ages_mus_song_info* out);
ages_result song_tracks(const Song& song, uint32_t first, uint32_t count, ages_mus_track_info* out,
                        uint32_t* out_total);
ages_result song_markers(const Song& song, int32_t kind, uint32_t first, uint32_t count, ages_mus_marker* out,
                         uint32_t* out_total);
ages_result song_convert(const Song& song, const ages_mus_position* positions, uint32_t count, ages_mus_time* out);

ages_result player_create(ages_plugin_ctx& ctx, const ages_mus_player_desc& desc, ages_mus_player* out);
ages_result player_destroy(ages_plugin_ctx& ctx, ages_mus_player player);
void players_destroy_all(ages_plugin_ctx& ctx);
ages_result player_post(ages_plugin_ctx& ctx, const ages_mus_command* commands, uint32_t count);
ages_result player_snapshot(ages_plugin_ctx& ctx, const ages_mus_player* players, uint32_t count,
                            ages_mus_player_state* out);
ages_result player_lookahead(ages_plugin_ctx& ctx, ages_mus_player player, uint32_t frames, uint32_t kind_mask,
                             ages_mus_event* out, uint32_t capacity, uint32_t* out_count, uint64_t* out_base);
ages_result render_range(ages_plugin_ctx& ctx, const ages_mus_render_packet& packet, uint32_t begin, uint32_t end);

// The asset id a command names, 0 for none.
uint64_t asset_id(const ages_mus_command& command);
// Kind, quantize, index and number ranges (not the handle, not the asset).
bool valid_command(const ages_mus_command& command);
// Allocate a player with these settings; not yet published. Null on failure.
Player* player_alloc(ages_plugin_ctx& ctx, const ages_mus_player_desc& desc, uint64_t handle);
// Release every hold and free the player. Nothing may be rendering it.
void free_player(ages_plugin_ctx& ctx, Player* player);

// Null if the handle is not a live player. Safe on every thread.
Player* find_player(ages_plugin_ctx& ctx, uint64_t handle);
// Drop the hold a command of `kind` took on `asset` (null is fine). AUDIO safe.
void release_asset(ages_plugin_ctx& ctx, int32_t kind, void* asset);
// Take that hold. AGES_ERR_NOT_FOUND for an unknown id. MAIN.
ages_result acquire_asset(ages_plugin_ctx& ctx, int32_t kind, uint64_t id, void** out);

ages_result state_save(ages_plugin_ctx& ctx, const ages_writer* out);
ages_result state_load(ages_plugin_ctx& ctx, const void* data, uint64_t size);

}  // namespace mus
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h) {}
    ages::Host host;
    ages::mus::SongRegistry songs;
    ages::mus::PatternRegistry patterns;
    ages::mus::Bank* bank = nullptr;
    // Player slots never move, so AUDIO may look up a handle while MAIN creates
    // another player. ids[i] is published with release and cleared on destroy.
    uint64_t ids[AGES_MUS_MAX_PLAYERS] = {};
    uint32_t generations[AGES_MUS_MAX_PLAYERS] = {};
    ages::mus::Player* players[AGES_MUS_MAX_PLAYERS] = {};
};

#endif  // AGES_MUSIC_CONTEXT_HPP
