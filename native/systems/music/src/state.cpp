// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The state blob: one PLYR chunk per player, followed by its CMDQ (commands not
// yet applied) and VOIC (voices and stems, written by the synth). Assets are
// stored by id and are not part of the state: the host registers them before
// loading. A missing asset leaves its place empty; commands naming one are
// dropped. Loading is all or nothing.
#include <string.h>

#include "ages/core/blob.hpp"
#include "src/context.hpp"
#include "src/render.hpp"

namespace ages {
namespace mus {

namespace {

constexpr uint32_t kChunkPlayer = AGES_FOURCC('P', 'L', 'Y', 'R');
constexpr uint32_t kChunkCommands = AGES_FOURCC('C', 'M', 'D', 'Q');
constexpr uint32_t kChunkVoices = AGES_FOURCC('V', 'O', 'I', 'C');

// No padding: every member is naturally aligned and the size is a multiple of 8.
struct SavedPlayer {
    uint64_t handle, user, seed, frames, song_id;
    uint32_t sample_rate, max_voices, capacity, used;
    ClockState clock;
    int32_t transport, pulse, metronome_on, metronome_off_tick;
    int32_t metronome_note;
    uint32_t block_count, block_dropped, lost;
    float master, master_step, master_target;
    uint32_t reserved;
    uint64_t instrument_ids[kSynthTracks];
    uint64_t stem_ids[AGES_MUS_MAX_STEMS];
    uint64_t pattern_ids[AGES_MUS_MAX_SEQUENCES];
    float track_gain[AGES_MUS_MAX_TRACKS];
    uint8_t muted[AGES_MUS_MAX_TRACKS];
};

struct SavedCommand {
    ages_mus_command cmd;
    int32_t due;
    int32_t scheduled;
};

void write_player(BlobWriter& w, const Player& p)
{
    const Playhead& head = p.play;
    SavedPlayer s;
    memset(&s, 0, sizeof s);
    s.handle = p.handle;
    s.user = p.user;
    s.seed = p.seed;
    s.frames = p.frames;
    s.song_id = head.song ? head.song->id : 0;
    s.sample_rate = p.sample_rate;
    s.max_voices = p.max_voices;
    s.capacity = p.capacity;
    s.used = p.used;
    const ClockState& c = head.clock.state();
    s.clock.position = c.position;
    s.clock.speed = c.speed;
    s.clock.tempo_override = c.tempo_override;
    s.clock.next_tick = c.next_tick;
    s.clock.loop_first = c.loop_first;
    s.clock.loop_length = c.loop_length;
    s.transport = head.transport;
    s.pulse = head.pulse;
    s.metronome_on = head.metronome_on;
    s.metronome_off_tick = head.metronome_off_tick;
    s.metronome_note = head.metronome_note;
    s.block_count = p.block.count;
    s.block_dropped = p.block.dropped;
    s.lost = p.lost;
    s.master = p.master;
    s.master_step = p.master_step;
    s.master_target = p.master_target;
    for (uint32_t t = 0; t < kSynthTracks; ++t) s.instrument_ids[t] = bank_instrument_id(p.instruments[t]);
    for (uint32_t i = 0; i < AGES_MUS_MAX_STEMS; ++i) s.stem_ids[i] = bank_sample_id(p.stems[i]);
    for (uint32_t i = 0; i < AGES_MUS_MAX_SEQUENCES; ++i)
        s.pattern_ids[i] = head.pattern[i] ? head.pattern[i]->id : 0;
    memcpy(s.track_gain, p.track_gain, sizeof s.track_gain);
    memcpy(s.muted, p.muted, sizeof s.muted);

    w.begin_chunk(kChunkPlayer, 1);
    w.put(s);
    w.write(&head.tracks, sizeof head.tracks);
    for (uint32_t i = 0; i < AGES_MUS_MAX_SEQUENCES; ++i) {
        const StepSlot& slot = head.slot[i];
        w.put(slot.sounding_mask);
        w.write(slot.note, sizeof slot.note);
        w.put(slot.start_tick);
        w.put(slot.page);
    }
    w.write(p.block.items, (uint64_t)p.block.count * sizeof p.block.items[0]);
    w.write(p.audio, sizeof p.audio);
    w.end_chunk();
}

void write_command(BlobWriter& w, const Queued& q)
{
    SavedCommand s;
    memset(&s, 0, sizeof s);
    s.cmd = q.cmd;
    s.due = q.due;
    s.scheduled = q.scheduled;
    w.put(s);
}

// ---- loading ----------------------------------------------------------------

// A missing asset is not an error: the place stays empty.
void* hold(ages_plugin_ctx& ctx, int32_t kind, uint64_t id)
{
    void* asset = nullptr;
    acquire_asset(ctx, kind, id, &asset);
    return asset;
}

ages_result read_player(ages_plugin_ctx& ctx, BlobReader& r, Player** out)
{
    SavedPlayer s;
    ages_result result = r.get(&s);
    if (result != AGES_OK) return result;
    if (!s.handle || (uint32_t)s.handle - 1u >= AGES_MUS_MAX_PLAYERS || s.used > AGES_MUS_BLOCK_FRAMES ||
        s.block_count > kBlockEvents || s.transport < 0 || s.transport > AGES_MUS_TRANSPORT_FINISHED ||
        s.pulse < 0 || s.pulse > AGES_MUS_QUANT_HALF_TRIPLET || !(s.clock.speed >= kMinSpeed) ||
        !(s.clock.speed <= kMaxSpeed) || !(s.clock.tempo_override >= 0.0f && s.clock.tempo_override <= kMaxBpm) ||
        !(s.clock.position > -1.0e15 && s.clock.position < 1.0e15) || s.clock.next_tick < -kMaxTick ||
        s.clock.next_tick > kMaxTick || s.clock.loop_first < 0 || s.clock.loop_length < 0 ||
        s.clock.loop_first > kMaxTick || s.clock.loop_length > kMaxTick - s.clock.loop_first ||
        (s.clock.loop_length && s.clock.loop_length < kMinLoopTicks) || !(s.master >= 0.0f) ||
        !(s.master_target >= 0.0f))
        return AGES_ERR_CORRUPT_DATA;

    const ages_mus_player_desc desc = {sizeof desc, AGES_MUS_PLAYER_DESC_VERSION, 0, s.user, s.seed,
                                       s.sample_rate, s.max_voices, s.capacity, 0};
    Player* p = player_alloc(ctx, desc, s.handle);
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    *out = p;  // the caller frees it on any failure from here on
    Playhead& head = p->play;
    set_song(*p, static_cast<Song*>(hold(ctx, AGES_MUS_CMD_SET_SONG, s.song_id)));
    head.clock.set_state(s.clock);
    p->frames = s.frames;
    p->used = s.used;
    head.transport = s.transport;
    head.pulse = s.pulse;
    head.metronome_on = s.metronome_on != 0;
    head.metronome_off_tick = s.metronome_off_tick;
    head.metronome_note = s.metronome_note;
    p->lost = s.lost;
    p->block.dropped = s.block_dropped;
    p->master = s.master;
    p->master_step = s.master_step;
    p->master_target = s.master_target;
    memcpy(p->track_gain, s.track_gain, sizeof s.track_gain);
    memcpy(p->muted, s.muted, sizeof s.muted);
    for (uint32_t t = 0; t < kSynthTracks; ++t)
        p->instruments[t] =
            static_cast<const Instrument*>(hold(ctx, AGES_MUS_CMD_BIND_TRACK, s.instrument_ids[t]));
    for (uint32_t i = 0; i < AGES_MUS_MAX_STEMS; ++i)
        p->stems[i] = static_cast<const Sample*>(hold(ctx, AGES_MUS_CMD_STEM_PLAY, s.stem_ids[i]));
    for (uint32_t i = 0; i < AGES_MUS_MAX_SEQUENCES; ++i)
        head.pattern[i] = static_cast<Pattern*>(hold(ctx, AGES_MUS_CMD_SET_PATTERN, s.pattern_ids[i]));

    if ((result = r.read(&head.tracks, sizeof head.tracks)) != AGES_OK) return result;
    for (uint32_t t = 0; t < AGES_MUS_MAX_TRACKS; ++t)
        for (uint32_t n = 0; n < 128; ++n)
            if (head.tracks.sounding[t][n] > 128) return AGES_ERR_CORRUPT_DATA;
    // Cursors are bounded by the track's event count when used.
    if (head.tracks.transpose_all < -127 || head.tracks.transpose_all > 127) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t t = 0; t < AGES_MUS_MAX_TRACKS; ++t)
        if (head.tracks.transpose[t] < -127 || head.tracks.transpose[t] > 127) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < AGES_MUS_MAX_SEQUENCES; ++i) {
        StepSlot& slot = head.slot[i];
        if ((result = r.get(&slot.sounding_mask)) != AGES_OK ||
            (result = r.read(slot.note, sizeof slot.note)) != AGES_OK ||
            (result = r.get(&slot.start_tick)) != AGES_OK || (result = r.get(&slot.page)) != AGES_OK)
            return result;
        const Pattern* pattern = head.pattern[i];
        if (slot.start_tick < -kMaxTick || slot.start_tick > kMaxTick) return AGES_ERR_CORRUPT_DATA;
        if (!pattern || slot.page >= pattern->page_count) slot.page = 0;
    }
    result = r.read(p->block.items, (uint64_t)s.block_count * sizeof p->block.items[0]);
    if (result != AGES_OK) return result;
    p->block.count = s.block_count;
    for (uint32_t e = 0; e < p->block.count; ++e)
        if (p->block.items[e].frame >= AGES_MUS_BLOCK_FRAMES || (uint32_t)p->block.items[e].kind > 31u)
            return AGES_ERR_CORRUPT_DATA;
    return r.read(p->audio, sizeof p->audio);
}

ages_result read_commands(ages_plugin_ctx& ctx, BlobReader& r, Player& p)
{
    // Saved pending commands first, then the queued ones (scheduled = -1).
    while (r.remaining() >= sizeof(SavedCommand)) {
        SavedCommand s;
        const ages_result result = r.get(&s);
        if (result != AGES_OK) return result;
        const bool queued = s.scheduled < 0;
        if (!valid_command(s.cmd) ||
            (queued ? p.tail - p.head >= p.capacity : p.pending_count >= AGES_MUS_MAX_PENDING))
            return AGES_ERR_CORRUPT_DATA;
        s.cmd.player.id = p.handle;
        const uint64_t id = asset_id(s.cmd);
        void* asset = hold(ctx, s.cmd.kind, id);
        if (id && !asset) continue;
        const Queued q = {s.cmd, asset, s.due, queued ? 0 : s.scheduled != 0};
        if (queued) p.ring[p.tail++ & (p.ring_size - 1)] = q;
        else p.pending[p.pending_count++] = q;
    }
    return AGES_OK;
}

}  // namespace

ages_result state_save(ages_plugin_ctx& ctx, const ages_writer* out)
{
    BlobWriter w(ctx.host, "music", AGES_MUS_STATE_SCHEMA);
    uint32_t generations[AGES_MUS_MAX_PLAYERS];
    memcpy(generations, ctx.generations, sizeof generations);
    w.begin_chunk(AGES_FOURCC('G', 'E', 'N', 'S'), 1);
    w.write(generations, sizeof generations);
    w.end_chunk();

    for (uint32_t i = 0; i < AGES_MUS_MAX_PLAYERS; ++i) {
        const Player* p = ctx.players[i];
        if (!p) continue;
        write_player(w, *p);

        w.begin_chunk(kChunkCommands, 1);
        for (uint32_t k = 0; k < p->pending_count; ++k) write_command(w, p->pending[k]);
        for (uint32_t at = p->head; at != p->tail; ++at) {
            Queued q = p->ring[at & (p->ring_size - 1)];
            q.scheduled = -1;
            write_command(w, q);
        }
        w.end_chunk();

        const size_t size = synth_state_size(p->synth);
        Array<uint8_t> voices;
        voices.init(ctx.host);
        if (!voices.resize((uint32_t)size)) return AGES_ERR_OUT_OF_MEMORY;
        if (size) synth_state_write(p->synth, voices.data());
        w.begin_chunk(kChunkVoices, 1);
        if (size) w.write(voices.data(), size);
        w.end_chunk();
    }
    return w.finish(out);
}

ages_result state_load(ages_plugin_ctx& ctx, const void* data, uint64_t size)
{
    BlobReader r;
    ages_result result = r.open(data, size, "music");
    if (result != AGES_OK) return result;
    if (r.schema() != AGES_MUS_STATE_SCHEMA) return AGES_ERR_VERSION;

    // Build the new players aside, then swap them in.
    Player* fresh[AGES_MUS_MAX_PLAYERS] = {};
    uint32_t generations[AGES_MUS_MAX_PLAYERS] = {};
    Player* last = nullptr;
    ages_state_chunk chunk;
    while (result == AGES_OK && r.next_chunk(&chunk)) {
        const bool known = chunk.tag == AGES_FOURCC('G', 'E', 'N', 'S') || chunk.tag == kChunkPlayer ||
                           chunk.tag == kChunkCommands || chunk.tag == kChunkVoices;
        if (!known) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) result = AGES_ERR_VERSION;
        } else if (chunk.version != 1) {
            result = AGES_ERR_VERSION;
        } else if (chunk.tag == AGES_FOURCC('G', 'E', 'N', 'S')) {
            result = r.read(generations, sizeof generations);
        } else if (chunk.tag == kChunkPlayer) {
            Player* p = nullptr;
            result = read_player(ctx, r, &p);
            if (p) {
                const uint32_t slot = (uint32_t)p->handle - 1u;
                if (result == AGES_OK && !fresh[slot]) {
                    fresh[slot] = last = p;
                } else {
                    free_player(ctx, p);
                    if (result == AGES_OK) result = AGES_ERR_CORRUPT_DATA;
                }
            }
        } else if (chunk.tag == kChunkCommands) {
            result = last ? read_commands(ctx, r, *last) : AGES_ERR_CORRUPT_DATA;
        } else if (chunk.tag == kChunkVoices) {
            if (!last) {
                result = AGES_ERR_CORRUPT_DATA;
                continue;
            }
            Array<uint8_t> voices;
            voices.init(ctx.host);
            const uint32_t length = (uint32_t)r.remaining();
            result = r.read_array(&voices, length);
            if (result == AGES_OK) result = synth_state_read(last->synth, ctx.bank, voices.data(), length);
            if (result == AGES_OK) synth_retain(last->synth, last->instruments, last->stems);
        }
    }

    if (result != AGES_OK) {
        for (uint32_t i = 0; i < AGES_MUS_MAX_PLAYERS; ++i)
            if (fresh[i]) free_player(ctx, fresh[i]);
        return result;
    }
    players_destroy_all(ctx);
    for (uint32_t i = 0; i < AGES_MUS_MAX_PLAYERS; ++i) {
        ctx.generations[i] = generations[i];
        if (!fresh[i]) continue;
        update_snapshot(*fresh[i]);
        ctx.players[i] = fresh[i];
        __atomic_store_n(&ctx.ids[i], fresh[i]->handle, __ATOMIC_RELEASE);
    }
    return AGES_OK;
}

}  // namespace mus
}  // namespace ages
