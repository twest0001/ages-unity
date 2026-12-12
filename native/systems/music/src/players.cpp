// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// MAIN and READ side of players: create, destroy, post, snapshots.
#include <math.h>
#include <string.h>

#include "src/context.hpp"
#include "src/player.hpp"
#include "src/render.hpp"

namespace ages {
namespace mus {
namespace {

uint32_t next_pow2(uint32_t v)
{
    uint32_t p = 1;
    while (p < v) p <<= 1;
    return p;
}

constexpr uint32_t kMaxCommandCapacity = 1u << 16;

}  // namespace

uint64_t asset_id(const ages_mus_command& c)
{
    switch (c.kind) {
    case AGES_MUS_CMD_SET_SONG:
    case AGES_MUS_CMD_BIND_TRACK:
    case AGES_MUS_CMD_SET_PATTERN:
    case AGES_MUS_CMD_BIND_SEQUENCE:
    case AGES_MUS_CMD_STEM_PLAY:
    case AGES_MUS_CMD_METRONOME: return c.bits;
    default: return 0;
    }
}

bool valid_command(const ages_mus_command& c)
{
    if (c.kind < AGES_MUS_CMD_PLAY || c.kind > AGES_MUS_CMD_MASTER_GAIN) return false;
    if (c.quantize < AGES_MUS_QUANT_NONE || c.quantize > AGES_MUS_QUANT_SECTION) return false;
    if (!isfinite(c.value) || !isfinite(c.seconds) || c.seconds < 0.0f) return false;
    switch (c.kind) {
    case AGES_MUS_CMD_SEEK: return c.index >= AGES_MUS_UNIT_TICK && c.index <= AGES_MUS_UNIT_SECTION;
    case AGES_MUS_CMD_BIND_TRACK:
    case AGES_MUS_CMD_TRACK_MUTE:
    case AGES_MUS_CMD_TRACK_GAIN:
    case AGES_MUS_CMD_NOTE_ON:
    case AGES_MUS_CMD_NOTE_OFF:
    case AGES_MUS_CMD_PITCH_BEND: return c.index < AGES_MUS_MAX_TRACKS;
    case AGES_MUS_CMD_TRANSPOSE: return c.index < AGES_MUS_MAX_TRACKS || c.index == AGES_MUS_NONE;
    case AGES_MUS_CMD_SET_PATTERN:
    case AGES_MUS_CMD_BIND_SEQUENCE:
    case AGES_MUS_CMD_PATTERN_PAGE: return c.index < AGES_MUS_MAX_SEQUENCES;
    case AGES_MUS_CMD_STEM_PLAY: return (c.index & ~AGES_MUS_STEM_LOOP) < AGES_MUS_MAX_STEMS && c.bits != 0;
    case AGES_MUS_CMD_STEM_STOP:
    case AGES_MUS_CMD_STEM_GAIN: return c.index < AGES_MUS_MAX_STEMS;
    case AGES_MUS_CMD_SET_PULSE: return c.bits <= AGES_MUS_QUANT_HALF_TRIPLET;
    default: return true;
    }
}

Player* find_player(ages_plugin_ctx& ctx, uint64_t handle)
{
    const uint32_t i = (uint32_t)handle - 1u;
    if (handle == AGES_NULL_ID || i >= AGES_MUS_MAX_PLAYERS) return nullptr;
    return __atomic_load_n(&ctx.ids[i], __ATOMIC_ACQUIRE) == handle ? ctx.players[i] : nullptr;
}

ages_result acquire_asset(ages_plugin_ctx& ctx, int32_t kind, uint64_t id, void** out)
{
    *out = nullptr;
    if (id == 0) return AGES_OK;
    switch (kind) {
    case AGES_MUS_CMD_SET_SONG: {
        Song* song = ctx.songs.find(id);
        if (song) __atomic_add_fetch(&song->holds, 1u, __ATOMIC_RELAXED);
        *out = song;
        break;
    }
    case AGES_MUS_CMD_SET_PATTERN: {
        Pattern* pattern = ctx.patterns.find(id);
        if (pattern) __atomic_add_fetch(&pattern->holds, 1u, __ATOMIC_RELAXED);
        *out = pattern;
        break;
    }
    case AGES_MUS_CMD_STEM_PLAY:
        *out = const_cast<Sample*>(bank_sample_acquire(ctx.bank, id));
        break;
    default:
        *out = const_cast<Instrument*>(bank_instrument_acquire(ctx.bank, id));
        break;
    }
    return *out ? AGES_OK : AGES_ERR_NOT_FOUND;
}

void release_asset(ages_plugin_ctx& ctx, int32_t kind, void* asset)
{
    if (!asset) return;
    switch (kind) {
    case AGES_MUS_CMD_SET_SONG:
        __atomic_sub_fetch(&static_cast<Song*>(asset)->holds, 1u, __ATOMIC_RELEASE);
        break;
    case AGES_MUS_CMD_SET_PATTERN:
        __atomic_sub_fetch(&static_cast<Pattern*>(asset)->holds, 1u, __ATOMIC_RELEASE);
        break;
    case AGES_MUS_CMD_STEM_PLAY: bank_sample_release(ctx.bank, static_cast<const Sample*>(asset)); break;
    default: bank_instrument_release(ctx.bank, static_cast<const Instrument*>(asset)); break;
    }
}

void free_player(ages_plugin_ctx& ctx, Player* p)
{
    for (uint32_t at = p->head; at != p->tail; ++at) {
        const Queued& q = p->ring[at & (p->ring_size - 1)];
        release_asset(ctx, q.cmd.kind, q.asset);
    }
    for (uint32_t i = 0; i < p->pending_count; ++i)
        release_asset(ctx, p->pending[i].cmd.kind, p->pending[i].asset);
    release_asset(ctx, AGES_MUS_CMD_SET_SONG, p->play.song);
    for (uint32_t s = 0; s < AGES_MUS_MAX_SEQUENCES; ++s)
        release_asset(ctx, AGES_MUS_CMD_SET_PATTERN, p->play.pattern[s]);
    for (uint32_t t = 0; t < kSynthTracks; ++t)
        release_asset(ctx, AGES_MUS_CMD_BIND_TRACK, const_cast<Instrument*>(p->instruments[t]));
    for (uint32_t s = 0; s < AGES_MUS_MAX_STEMS; ++s)
        release_asset(ctx, AGES_MUS_CMD_STEM_PLAY, const_cast<Sample*>(p->stems[s]));
    ctx.host.free(p->ring);
    ctx.host.free(p->synth_memory);
    ctx.host.free(p);
}

// Allocate a player with the given settings; not yet published. Null on failure.
Player* player_alloc(ages_plugin_ctx& ctx, const ages_mus_player_desc& desc, uint64_t handle)
{
    const uint32_t voices = desc.max_voices ? desc.max_voices : AGES_MUS_DEFAULT_VOICES;
    const uint32_t capacity = desc.command_capacity ? desc.command_capacity : AGES_MUS_DEFAULT_COMMANDS;
    if (voices > AGES_MUS_MAX_VOICES || capacity > kMaxCommandCapacity ||
        desc.sample_rate < AGES_MUS_MIN_SAMPLE_RATE || desc.sample_rate > AGES_MUS_MAX_SAMPLE_RATE)
        return nullptr;

    Player* p = static_cast<Player*>(ctx.host.alloc_bytes(sizeof(Player), 16));
    if (!p) return nullptr;
    memset(static_cast<void*>(p), 0, sizeof *p);
    p->handle = handle;
    p->user = desc.user;
    p->seed = desc.seed ? desc.seed : handle;
    p->sample_rate = desc.sample_rate;
    p->max_voices = voices;
    p->capacity = capacity;
    p->ring_size = next_pow2(capacity);
    p->ring = static_cast<Queued*>(ctx.host.alloc_bytes((uint64_t)p->ring_size * sizeof(Queued), 16));
    p->synth_memory = ctx.host.alloc_bytes(synth_bytes(voices, desc.sample_rate), 16);
    if (!p->ring || !p->synth_memory) {
        ctx.host.free(p->ring);
        ctx.host.free(p->synth_memory);
        ctx.host.free(p);
        return nullptr;
    }
    p->synth = synth_init(p->synth_memory, voices, desc.sample_rate, p->seed);
    p->play.clock = Clock();
    p->play.metronome_off_tick = 0x7FFFFFFF;
    for (uint32_t t = 0; t < AGES_MUS_MAX_TRACKS; ++t) p->track_gain[t] = 1.0f;
    p->master = p->master_target = 1.0f;
    p->used = AGES_MUS_BLOCK_FRAMES;
    return p;
}

ages_result player_create(ages_plugin_ctx& ctx, const ages_mus_player_desc& desc, ages_mus_player* out)
{
    out->id = AGES_NULL_ID;
    uint32_t slot = 0;
    while (slot < AGES_MUS_MAX_PLAYERS && ctx.players[slot]) ++slot;
    if (slot == AGES_MUS_MAX_PLAYERS) return AGES_ERR_OUT_OF_MEMORY;
    if (desc.sample_rate < AGES_MUS_MIN_SAMPLE_RATE || desc.sample_rate > AGES_MUS_MAX_SAMPLE_RATE ||
        desc.max_voices > AGES_MUS_MAX_VOICES || desc.command_capacity > kMaxCommandCapacity)
        return AGES_ERR_INVALID_ARG;
    void* song = nullptr;
    const ages_result found = acquire_asset(ctx, AGES_MUS_CMD_SET_SONG, desc.song_id, &song);
    if (found != AGES_OK) return found;

    const uint32_t generation = ctx.generations[slot] + 1u;
    const uint64_t handle = (uint64_t)generation << 32 | (slot + 1u);
    Player* p = player_alloc(ctx, desc, handle);
    if (!p) {
        release_asset(ctx, AGES_MUS_CMD_SET_SONG, song);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    set_song(*p, static_cast<Song*>(song));
    if (desc.flags & AGES_MUS_PLAYER_AUTOPLAY) p->play.transport = AGES_MUS_TRANSPORT_PLAYING;
    update_snapshot(*p);

    ctx.generations[slot] = generation;
    ctx.players[slot] = p;
    __atomic_store_n(&ctx.ids[slot], handle, __ATOMIC_RELEASE);
    out->id = handle;
    return AGES_OK;
}

ages_result player_destroy(ages_plugin_ctx& ctx, ages_mus_player player)
{
    Player* p = find_player(ctx, player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const uint32_t slot = (uint32_t)player.id - 1u;
    __atomic_store_n(&ctx.ids[slot], AGES_NULL_ID, __ATOMIC_RELEASE);
    ctx.players[slot] = nullptr;
    free_player(ctx, p);
    return AGES_OK;
}

void players_destroy_all(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < AGES_MUS_MAX_PLAYERS; ++i) {
        if (!ctx.players[i]) continue;
        __atomic_store_n(&ctx.ids[i], AGES_NULL_ID, __ATOMIC_RELEASE);
        free_player(ctx, ctx.players[i]);
        ctx.players[i] = nullptr;
    }
}

ages_result player_post(ages_plugin_ctx& ctx, const ages_mus_command* commands, uint32_t count)
{
    if (count && !commands) return AGES_ERR_INVALID_ARG;
    ages_result first_error = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_mus_command& c = commands[i];
        Player* p = find_player(ctx, c.player.id);
        ages_result result = AGES_OK;
        if (!p) result = AGES_ERR_INVALID_HANDLE;
        else if (!valid_command(c)) result = AGES_ERR_INVALID_ARG;
        else if (p->tail - __atomic_load_n(&p->head, __ATOMIC_ACQUIRE) >= p->capacity)
            result = AGES_ERR_BUFFER_TOO_SMALL;
        if (result == AGES_OK) {
            void* asset = nullptr;
            result = acquire_asset(ctx, c.kind, asset_id(c), &asset);
            if (result == AGES_OK) {
                p->ring[p->tail & (p->ring_size - 1)] = Queued{c, asset, 0, 0};
                __atomic_store_n(&p->tail, p->tail + 1u, __ATOMIC_RELEASE);
            }
        }
        if (result != AGES_OK && first_error == AGES_OK) first_error = result;
    }
    return first_error;
}

ages_result player_snapshot(ages_plugin_ctx& ctx, const ages_mus_player* players, uint32_t count,
                            ages_mus_player_state* out)
{
    if (count && (!players || !out)) return AGES_ERR_INVALID_ARG;
    ages_result first_error = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result result = AGES_OK;
        Player* p = find_player(ctx, players[i].id);
        if (out[i].size < sizeof out[i] || out[i].version < AGES_MUS_PLAYER_STATE_VERSION)
            result = AGES_ERR_INVALID_ARG;
        else if (!p) result = AGES_ERR_INVALID_HANDLE;
        else if (!read_consistent(*p, &p->snapshot, &out[i], sizeof out[i])) result = AGES_ERR_STATE;
        else {
            out[i].queue_used =
                __atomic_load_n(&p->tail, __ATOMIC_ACQUIRE) - __atomic_load_n(&p->head, __ATOMIC_ACQUIRE);
            out[i].queue_capacity = p->capacity;
        }
        if (result != AGES_OK && first_error == AGES_OK) first_error = result;
    }
    return first_error;
}

}  // namespace mus
}  // namespace ages
