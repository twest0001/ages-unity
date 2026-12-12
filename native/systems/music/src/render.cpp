// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// AUDIO: render_range, in internal blocks of AGES_MUS_BLOCK_FRAMES whose surplus
// carries over to the next call. READ: snapshots and lookahead.
#include <string.h>

#include "src/commands.hpp"
#include "src/context.hpp"
#include "src/render.hpp"

namespace ages {
namespace mus {
namespace {

constexpr uint32_t kReadRetries = 100000;
constexpr uint32_t kMaxLookaheadFrames = 1u << 24;

void run_block(ages_plugin_ctx& ctx, Player& p)
{
    p.lost += p.block.dropped;
    p.block.count = 0;
    p.block.dropped = 0;
    if (p.lost) {
        p.block.add(AGES_MUS_EVENT_DROPPED, p.lost, 0, p.play.clock.next_tick(), 0.0f, 0);
        p.lost = 0;
    }

    run_commands_and_clock(ctx, p, p.frames);

    // Stems follow the song around a loop. The jump falls `frame` into this
    // block, so start them that much early to stay aligned afterwards.
    for (uint32_t e = 0; p.play.song && e < p.block.count; ++e) {
        const ages_mus_event& event = p.block.items[e];
        if (event.kind != AGES_MUS_EVENT_LOOP) continue;
        const double seconds = p.play.song->midi.tempo.tick_to_ms((double)event.tick) / 1000.0 -
                               (double)event.frame / (double)p.sample_rate;
        for (uint32_t s = 0; s < AGES_MUS_MAX_STEMS; ++s)
            if (p.stems[s]) synth_stem_seek(p.synth, s, seconds);
    }

    memset(p.audio, 0, sizeof p.audio);
    if (p.play.transport != AGES_MUS_TRANSPORT_PAUSED)
        synth_render(p.synth, p.audio, p.play.clock.bpm() * p.play.clock.speed());
    for (uint32_t f = 0; f < AGES_MUS_BLOCK_FRAMES; ++f) {
        if (p.master != p.master_target) {
            p.master += p.master_step;
            if ((p.master_step >= 0.0f && p.master >= p.master_target) ||
                (p.master_step <= 0.0f && p.master <= p.master_target))
                p.master = p.master_target;
        }
        p.audio[2 * f] *= p.master;
        p.audio[2 * f + 1] *= p.master;
    }
    for (uint32_t s = 0; s < AGES_MUS_MAX_STEMS; ++s) {
        if (!p.stems[s] || synth_stem_sample(p.synth, s) == p.stems[s]) continue;
        release_asset(ctx, AGES_MUS_CMD_STEM_PLAY, const_cast<Sample*>(p.stems[s]));
        p.stems[s] = nullptr;
    }
    p.used = 0;
}

void render_item(ages_plugin_ctx& ctx, const ages_mus_render_packet& packet, uint32_t index)
{
    ages_mus_render_item& item = packet.items[index];
    item.frames_written = 0;
    item.event_count = 0;
    Player* p = find_player(ctx, item.player.id);
    const bool channels_ok = !item.out || item.out_channels == 1 || item.out_channels == 2;
    if (!p || !channels_ok) {
        item.status = p ? AGES_ERR_INVALID_ARG : AGES_ERR_INVALID_HANDLE;
        if (item.out && channels_ok && !(item.flags & AGES_MUS_RENDER_MIX))
            memset(item.out, 0, (size_t)packet.frames * item.out_channels * sizeof(float));
        return;
    }

    __atomic_store_n(&p->seq, p->seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);

    ages_mus_event* events =
        packet.events ? packet.events + (size_t)index * packet.events_per_item : nullptr;
    uint32_t written = 0, count = 0;
    bool overflow = false;
    while (written < packet.frames) {
        if (p->used >= AGES_MUS_BLOCK_FRAMES) run_block(ctx, *p);
        uint32_t take = AGES_MUS_BLOCK_FRAMES - p->used;
        if (take > packet.frames - written) take = packet.frames - written;
        if (item.out) {
            const bool mix = (item.flags & AGES_MUS_RENDER_MIX) != 0;
            const float* in = p->audio + 2 * p->used;
            float* out = item.out + (size_t)written * item.out_channels;
            for (uint32_t f = 0; f < take; ++f) {
                if (item.out_channels == 2) {
                    out[2 * f] = (mix ? out[2 * f] : 0.0f) + in[2 * f];
                    out[2 * f + 1] = (mix ? out[2 * f + 1] : 0.0f) + in[2 * f + 1];
                } else {
                    out[f] = (mix ? out[f] : 0.0f) + 0.5f * (in[2 * f] + in[2 * f + 1]);
                }
            }
        }
        for (uint32_t e = 0; events && e < p->block.count; ++e) {
            const ages_mus_event& event = p->block.items[e];
            if (event.frame < p->used || event.frame >= p->used + take) continue;
            if (count == packet.events_per_item) {
                overflow = true;
                break;
            }
            events[count] = event;
            events[count++].frame = written + (event.frame - p->used);
        }
        p->used += take;
        p->frames += take;
        written += take;
    }
    item.frames_written = written;
    item.event_count = overflow ? packet.events_per_item + 1u : count;
    item.status = p->play.transport;
    update_snapshot(*p);

    __atomic_store_n(&p->seq, p->seq + 1u, __ATOMIC_RELEASE);
}

// Index of the marker in force at `tick`, -1 before the first.
int32_t marker_in_force(const Array<SongMarker>& list, int32_t tick)
{
    uint32_t lo = 0, hi = list.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (list[mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    return (int32_t)lo - 1;
}

}  // namespace

void set_song(Player& p, Song* song)
{
    Playhead& head = p.play;
    const float speed = head.clock.speed();
    const float tempo = head.clock.state().tempo_override;
    head.song = song;
    head.clock.init(song ? &song->midi.tempo : nullptr, p.sample_rate);
    head.clock.set_speed(speed);
    head.clock.set_tempo(tempo);
    head.tracks.clear_sounding();
    if (!song) return;
    head.tracks.seek(song->midi, 0);
    if ((song->flags & AGES_MUS_SONG_LOOP) && song->length_ticks >= kMinLoopTicks)
        head.clock.set_loop(0, song->length_ticks);
}

void update_snapshot(Player& p)
{
    const Playhead& head = p.play;
    ages_mus_player_state& s = p.snapshot;
    s.size = sizeof s;
    s.version = AGES_MUS_PLAYER_STATE_VERSION;
    s.transport = head.transport;
    s.tick = head.clock.next_tick();
    s.speed = head.clock.speed();
    s.bpm = head.clock.bpm();
    s.bar = 1;
    s.beat = 1.0f;
    s.ms = 0.0;
    s.numerator = s.denominator = 4;
    s.section = s.chord = -1;
    s.song_id = 0;
    if (head.song) {
        const MidiSong& m = head.song->midi;
        const BarPosition at = m.bars.position((double)s.tick);
        s.bar = at.bar;
        s.beat = (float)at.beat;
        s.numerator = at.numerator;
        s.denominator = at.denominator;
        s.ms = m.tempo.tick_to_ms((double)s.tick);
        s.section = marker_in_force(m.sections, s.tick);
        s.chord = marker_in_force(m.chords, s.tick);
        s.song_id = head.song->id;
    }
    s.loop_start_tick = head.clock.state().loop_first;
    s.loop_length_ticks = head.clock.state().loop_length;
    s.frames_rendered = p.frames;
    s.user = p.user;
    s.sample_rate = p.sample_rate;
    s.voices = synth_voice_count(p.synth);
}

bool read_consistent(const Player& p, const void* from, void* to, size_t size)
{
    for (uint32_t i = 0; i < kReadRetries; ++i) {
        const uint32_t before = __atomic_load_n(&p.seq, __ATOMIC_ACQUIRE);
        if (before & 1u) continue;
        memcpy(to, from, size);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&p.seq, __ATOMIC_RELAXED) == before) return true;
    }
    return false;
}

ages_result render_range(ages_plugin_ctx& ctx, const ages_mus_render_packet& packet, uint32_t begin, uint32_t end)
{
    if (end > packet.item_count || begin > end || packet.frames == 0 || (begin < end && !packet.items))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) render_item(ctx, packet, i);
    return AGES_OK;
}

ages_result player_lookahead(ages_plugin_ctx& ctx, ages_mus_player player, uint32_t frames, uint32_t kind_mask,
                             ages_mus_event* out, uint32_t capacity, uint32_t* out_count, uint64_t* out_base)
{
    if (!out_count || !out_base || (capacity && !out) || frames > kMaxLookaheadFrames)
        return AGES_ERR_INVALID_ARG;
    const Player* p = find_player(ctx, player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;

    constexpr uint32_t kKinds =
        1u << AGES_MUS_EVENT_BEAT | 1u << AGES_MUS_EVENT_BAR | 1u << AGES_MUS_EVENT_SECTION |
        1u << AGES_MUS_EVENT_CHORD | 1u << AGES_MUS_EVENT_TEXT | 1u << AGES_MUS_EVENT_NOTE_ON |
        1u << AGES_MUS_EVENT_NOTE_OFF | 1u << AGES_MUS_EVENT_PULSE | 1u << AGES_MUS_EVENT_LOOP |
        1u << AGES_MUS_EVENT_TEMPO;
    const uint32_t mask = kind_mask & kKinds;

    // A copy of everything the next blocks depend on.
    struct Copy {
        Playhead play;
        BlockEvents block;
        uint32_t used;
        uint64_t frames;
    } copy;
    bool stable = false;
    for (uint32_t i = 0; i < kReadRetries && !stable; ++i) {
        const uint32_t before = __atomic_load_n(&p->seq, __ATOMIC_ACQUIRE);
        if (before & 1u) continue;
        memcpy((void*)&copy.play, &p->play, sizeof copy.play);
        memcpy((void*)&copy.block, &p->block, sizeof copy.block);
        copy.used = p->used;
        copy.frames = p->frames;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        stable = __atomic_load_n(&p->seq, __ATOMIC_RELAXED) == before;
    }
    if (!stable) return AGES_ERR_STATE;

    uint32_t count = 0;
    const auto emit = [&](const ages_mus_event& event, uint32_t offset) {
        if (offset >= frames || !(mask >> event.kind & 1u)) return;
        if (count < capacity) {
            out[count] = event;
            out[count].frame = offset;
        }
        ++count;
    };

    for (uint32_t e = 0; e < copy.block.count; ++e)
        if (copy.block.items[e].frame >= copy.used)
            emit(copy.block.items[e], copy.block.items[e].frame - copy.used);

    uint32_t offset = AGES_MUS_BLOCK_FRAMES - copy.used;
    while (offset < frames && copy.play.transport == AGES_MUS_TRANSPORT_PLAYING && copy.play.song) {
        copy.block.count = 0;
        advance_block(copy.play, copy.block, nullptr, nullptr, nullptr);
        for (uint32_t e = 0; e < copy.block.count; ++e)
            emit(copy.block.items[e], offset + copy.block.items[e].frame);
        offset += AGES_MUS_BLOCK_FRAMES;
    }
    *out_count = count;
    *out_base = copy.frames;
    return count > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace mus
}  // namespace ages
