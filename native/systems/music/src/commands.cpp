// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Commands taking effect on the audio side: from the queue, now or on a musical
// boundary.
#include "src/commands.hpp"

#include "src/context.hpp"
#include "src/quantize.hpp"
#include "src/render.hpp"

namespace ages {
namespace mus {
namespace {

constexpr int32_t kLoopPoint = 0x7FFFFFFE;  // `due` passed by advance_block at a loop

uint32_t ramp_frames(const Player& p, float seconds)
{
    const double frames = (double)seconds * (double)p.sample_rate;
    return frames < 4.0e9 ? (uint32_t)frames : 4000000000u;
}

// Put `instrument` (a hold, or null) on a synth track and drop the old hold.
void bind(ages_plugin_ctx& ctx, Player& p, uint32_t track, const Instrument* instrument)
{
    const Instrument* old = p.instruments[track];
    p.instruments[track] = instrument;
    if (!old) return;
    bool still_bound = false;
    for (uint32_t t = 0; t < kSynthTracks; ++t) still_bound = still_bound || p.instruments[t] == old;
    if (!still_bound) synth_detach(p.synth, old);
    release_asset(ctx, AGES_MUS_CMD_BIND_TRACK, const_cast<Instrument*>(old));
}

void restore_song_loop(Playhead& head)
{
    const Song* song = head.song;
    if (song && (song->flags & AGES_MUS_SONG_LOOP) && song->length_ticks >= kMinLoopTicks)
        head.clock.set_loop(0, song->length_ticks);
    else
        head.clock.set_loop(0, 0);
}

double song_seconds(const Playhead& head, int32_t tick)
{
    return head.song ? head.song->midi.tempo.tick_to_ms((double)tick) / 1000.0 : 0.0;
}

void set_transport(Output& out, int32_t transport, int32_t tick)
{
    if (out.head.transport == transport) return;
    out.head.transport = transport;
    out.events.add(AGES_MUS_EVENT_TRANSPORT, (uint32_t)transport, out.frame(tick), tick, 0.0f, 0);
}

// After a jump, boundaries chosen beyond `after` no longer mean anything: pick
// them again from the new position.
void reschedule(Player& p, int32_t after)
{
    for (uint32_t i = 0; i < p.pending_count; ++i)
        if (p.pending[i].due > after) p.pending[i].scheduled = 0;
}

void seek_to(Player& p, Output& out, int32_t tick)
{
    reschedule(p, out.first);
    silence(out, out.first);  // note-offs at the current position
    jump(out, tick);
    const int32_t at = p.play.clock.next_tick();
    out.first = at;  // events after the jump belong to this frame too
    out.events.add(AGES_MUS_EVENT_SEEK, 0, out.frame(at), at, 0.0f, (uint64_t)(int64_t)at);
    for (uint32_t s = 0; s < AGES_MUS_MAX_STEMS; ++s)
        if (p.stems[s]) synth_stem_seek(p.synth, s, song_seconds(p.play, at));
    if (p.play.transport == AGES_MUS_TRANSPORT_FINISHED) set_transport(out, AGES_MUS_TRANSPORT_STOPPED, at);
}

bool seek_target(const MidiSong& song, const ages_mus_command& c, int32_t* out)
{
    double tick = 0.0;
    switch (c.index) {
    case AGES_MUS_UNIT_TICK: tick = (double)(int64_t)c.bits; break;
    case AGES_MUS_UNIT_MS: tick = song.tempo.ms_to_tick((double)c.value); break;
    case AGES_MUS_UNIT_BAR_BEAT: tick = song.bars.tick_at((int32_t)(int64_t)c.bits, (double)c.value); break;
    case AGES_MUS_UNIT_SECTION:
        if (c.bits >= song.sections.size()) return false;
        tick = (double)song.sections[(uint32_t)c.bits].tick;
        break;
    default: return false;
    }
    if (!(tick > 0.0)) tick = 0.0;
    *out = tick < (double)kMaxTick ? (int32_t)(tick + 1.0e-6) : kMaxTick;
    return true;
}

}  // namespace

bool apply_command(ages_plugin_ctx& ctx, Player& p, Queued& q, uint32_t frame, int32_t tick, bool mid_block)
{
    const ages_mus_command& c = q.cmd;
    Playhead& head = p.play;
    // frame(tick) == `frame` for everything this command does.
    Output out = {head, p.block, p.synth, p.instruments, tick, (int32_t)frame, (int32_t)AGES_MUS_BLOCK_FRAMES};
    bool moved = false;

    switch (c.kind) {
    case AGES_MUS_CMD_PLAY:
        if (head.transport == AGES_MUS_TRANSPORT_FINISHED) seek_to(p, out, 0);
        set_transport(out, AGES_MUS_TRANSPORT_PLAYING, head.clock.next_tick());
        break;
    case AGES_MUS_CMD_STOP:
        seek_to(p, out, 0);
        for (uint32_t s = 0; s < AGES_MUS_MAX_STEMS; ++s)
            if (p.stems[s]) synth_stem_stop(p.synth, s, frame, ramp_frames(p, c.seconds));
        set_transport(out, AGES_MUS_TRANSPORT_STOPPED, 0);
        moved = true;
        break;
    case AGES_MUS_CMD_PAUSE:
        if (head.transport != AGES_MUS_TRANSPORT_PLAYING) break;
        if (mid_block) head.clock.seek(tick);
        set_transport(out, AGES_MUS_TRANSPORT_PAUSED, tick);
        moved = true;
        break;
    case AGES_MUS_CMD_CONTINUE:
        if (head.transport == AGES_MUS_TRANSPORT_PAUSED) set_transport(out, AGES_MUS_TRANSPORT_PLAYING, tick);
        break;
    case AGES_MUS_CMD_SEEK: {
        int32_t target;
        if (!head.song || !seek_target(head.song->midi, c, &target)) break;
        seek_to(p, out, target);
        moved = true;
        break;
    }
    case AGES_MUS_CMD_SET_SPEED: head.clock.set_speed(c.value); break;
    case AGES_MUS_CMD_SET_TEMPO:
        head.clock.set_tempo(c.value);
        p.block.add(AGES_MUS_EVENT_TEMPO, 0, frame, tick, head.clock.bpm(), 0);
        break;
    case AGES_MUS_CMD_SET_LOOP: {
        const int32_t first = (int32_t)(uint32_t)c.bits;
        const int32_t length = (int32_t)(uint32_t)(c.bits >> 32);
        if (length == 0) restore_song_loop(head);
        else head.clock.set_loop(first, length);
        break;
    }
    case AGES_MUS_CMD_LOOP_SECTION:
    case AGES_MUS_CMD_JUMP_SECTION: {
        if (!head.song) break;
        const Array<SongMarker>& sections = head.song->midi.sections;
        if (c.kind == AGES_MUS_CMD_LOOP_SECTION && c.index == AGES_MUS_NONE) {
            restore_song_loop(head);
        } else if (c.index < sections.size()) {
            const int32_t start = sections[c.index].tick;
            const int32_t end =
                c.index + 1 < sections.size() ? sections[c.index + 1].tick : head.song->length_ticks;
            if (c.kind == AGES_MUS_CMD_LOOP_SECTION) {
                head.clock.set_loop(start, end - start);
            } else {
                seek_to(p, out, start);
                moved = true;
            }
        }
        break;
    }
    case AGES_MUS_CMD_SET_SONG: {
        silence(out, tick);
        Song* old = head.song;
        set_song(p, static_cast<Song*>(q.asset));
        q.asset = nullptr;
        release_asset(ctx, AGES_MUS_CMD_SET_SONG, old);
        reschedule(p, -kMaxTick - 1);
        moved = true;
        break;
    }
    case AGES_MUS_CMD_BIND_TRACK:
        bind(ctx, p, c.index, static_cast<const Instrument*>(q.asset));
        q.asset = nullptr;
        break;
    case AGES_MUS_CMD_BIND_SEQUENCE:
        bind(ctx, p, kPatternTrack0 + c.index, static_cast<const Instrument*>(q.asset));
        q.asset = nullptr;
        break;
    case AGES_MUS_CMD_METRONOME:
        bind(ctx, p, kMetronomeTrack, static_cast<const Instrument*>(q.asset));
        head.metronome_on = q.asset != nullptr;
        q.asset = nullptr;
        synth_track_gain(p.synth, kMetronomeTrack, c.value > 0.0f ? c.value : 0.0f, 0);
        break;
    case AGES_MUS_CMD_SET_PATTERN: {
        const uint32_t s = c.index;
        head.slot[s].all_off(s, tick, out);
        release_asset(ctx, AGES_MUS_CMD_SET_PATTERN, head.pattern[s]);
        head.pattern[s] = static_cast<Pattern*>(q.asset);
        q.asset = nullptr;
        int32_t start = 0;
        const Pattern* pattern = head.pattern[s];
        if (pattern && !(pattern->flags & AGES_MUS_PATTERN_LOOP)) {
            const int32_t step = pattern->step_ticks;
            start = (tick + step - 1) / step * step;  // one-shot: the next step
        }
        head.slot[s].reset(start);
        break;
    }
    case AGES_MUS_CMD_PATTERN_PAGE: {
        const Pattern* pattern = head.pattern[c.index];
        if (pattern)
            head.slot[c.index].page =
                c.bits < pattern->page_count ? (uint32_t)c.bits : pattern->page_count - 1u;
        break;
    }
    case AGES_MUS_CMD_TRACK_MUTE:
    case AGES_MUS_CMD_TRACK_GAIN:
        if (c.kind == AGES_MUS_CMD_TRACK_MUTE) p.muted[c.index] = c.value != 0.0f;
        else p.track_gain[c.index] = c.value > 0.0f ? c.value : 0.0f;
        synth_track_gain(p.synth, c.index, p.muted[c.index] ? 0.0f : p.track_gain[c.index],
                         ramp_frames(p, c.seconds));
        break;
    case AGES_MUS_CMD_TRANSPOSE: {
        const float v = c.value > 127.0f ? 127.0f : c.value < -127.0f ? -127.0f : c.value;
        if (c.index == AGES_MUS_NONE) head.tracks.transpose_all = (int32_t)v;
        else head.tracks.transpose[c.index] = (int32_t)v;
        break;
    }
    case AGES_MUS_CMD_STEM_PLAY: {
        const uint32_t s = c.index & ~AGES_MUS_STEM_LOOP;
        const Sample* sample = static_cast<const Sample*>(q.asset);
        synth_stem_play(p.synth, s, sample, song_seconds(head, tick), frame, c.index & AGES_MUS_STEM_LOOP,
                        c.value, ramp_frames(p, c.seconds));
        // The slot no longer touches the old sample.
        release_asset(ctx, AGES_MUS_CMD_STEM_PLAY, const_cast<Sample*>(p.stems[s]));
        p.stems[s] = sample;
        q.asset = nullptr;
        break;
    }
    case AGES_MUS_CMD_STEM_STOP: synth_stem_stop(p.synth, c.index, frame, ramp_frames(p, c.seconds)); break;
    case AGES_MUS_CMD_STEM_GAIN:
        synth_stem_gain(p.synth, c.index, c.value, ramp_frames(p, c.seconds));
        break;
    case AGES_MUS_CMD_NOTE_ON:
    case AGES_MUS_CMD_NOTE_OFF: {
        const int32_t note = (int32_t)(c.bits & 0x7Fu);
        const int32_t velocity = (int32_t)((c.bits >> 8) & 0x7Fu);
        const uint32_t key = kLiveKey | c.index << 8 | (uint32_t)note;
        if (c.kind == AGES_MUS_CMD_NOTE_ON && velocity) out.note_on(c.index, key, note, velocity, tick);
        else out.note_off(c.index, key, note, tick);
        break;
    }
    case AGES_MUS_CMD_PITCH_BEND: synth_pitch_bend(p.synth, c.index, c.value); break;
    case AGES_MUS_CMD_ALL_NOTES_OFF:
        silence(out, tick);
        synth_all_notes_off(p.synth, AGES_MUS_NONE, false);
        break;
    case AGES_MUS_CMD_SET_PULSE: head.pulse = (int32_t)c.bits; break;
    case AGES_MUS_CMD_MASTER_GAIN: {
        p.master_target = c.value > 0.0f ? c.value : 0.0f;
        const uint32_t frames = ramp_frames(p, c.seconds);
        if (frames) p.master_step = (p.master_target - p.master) / (float)frames;
        else p.master = p.master_target;
        break;
    }
    default: break;
    }

    if (c.tag) p.block.add(AGES_MUS_EVENT_CUE, (uint32_t)c.kind, frame, tick, 0.0f, c.tag, c.tag);
    release_asset(ctx, c.kind, q.asset);  // whatever was not taken over
    q.asset = nullptr;
    return moved;
}

namespace {

void remove_pending(Player& p, uint32_t i)
{
    for (uint32_t k = i + 1; k < p.pending_count; ++k) p.pending[k - 1] = p.pending[k];
    --p.pending_count;
}

struct Due {
    ages_plugin_ctx* ctx;
    Player* player;
};

bool apply_due(void* user, int32_t due, uint32_t frame)
{
    const Due& d = *static_cast<const Due*>(user);
    Player& p = *d.player;
    const int32_t tick = due >= kLoopPoint ? p.play.clock.state().loop_first : due;
    bool moved = false;
    for (uint32_t i = 0; i < p.pending_count;) {
        if (!p.pending[i].scheduled || p.pending[i].due > due) {
            ++i;
            continue;
        }
        Queued q = p.pending[i];
        remove_pending(p, i);
        moved = apply_command(*d.ctx, p, q, frame, tick, true) || moved;
    }
    return moved;
}

}  // namespace

void run_commands_and_clock(ages_plugin_ctx& ctx, Player& p, uint64_t block_start)
{
    const uint32_t tail = __atomic_load_n(&p.tail, __ATOMIC_ACQUIRE);
    uint32_t head = p.head;
    for (; head != tail; ++head) {
        const Queued& q = p.ring[head & (p.ring_size - 1)];
        if (p.pending_count < AGES_MUS_MAX_PENDING) {
            p.pending[p.pending_count++] = q;
        } else {
            release_asset(ctx, q.cmd.kind, q.asset);
            ++p.lost;
        }
    }
    __atomic_store_n(&p.head, head, __ATOMIC_RELEASE);

    for (uint32_t i = 0; i < p.pending_count;) {
        Queued& waiting = p.pending[i];
        const uint64_t at = waiting.cmd.at_frame;
        const bool playing = p.play.transport == AGES_MUS_TRANSPORT_PLAYING && p.play.song;
        if (at >= block_start + AGES_MUS_BLOCK_FRAMES || (waiting.scheduled && playing)) {
            ++i;
            continue;
        }
        if (!waiting.scheduled && playing && waiting.cmd.quantize != AGES_MUS_QUANT_NONE) {
            waiting.due = next_boundary(p.play.song->midi, waiting.cmd.quantize, p.play.clock.next_tick());
            waiting.scheduled = 1;
            ++i;
            continue;
        }
        Queued q = waiting;
        remove_pending(p, i);
        const uint32_t frame = at > block_start ? (uint32_t)(at - block_start) : 0u;
        apply_command(ctx, p, q, frame, p.play.clock.next_tick(), false);
    }

    if (p.play.transport == AGES_MUS_TRANSPORT_PLAYING && p.play.song) {
        Pending pending;
        pending.items = p.pending;
        pending.count = p.pending_count;
        Due due = {&ctx, &p};
        // The count changes as commands apply, so the view is refreshed by the hook.
        struct Refresh {
            static bool call(void* user, int32_t tick, uint32_t frame)
            {
                Refresh& r = *static_cast<Refresh*>(user);
                const bool moved = apply_due(&r.due, tick, frame);
                r.view->count = r.due.player->pending_count;
                return moved;
            }
            Due due;
            Pending* view;
        } refresh = {due, &pending};
        const BlockHooks hooks = {&pending, &Refresh::call, &refresh};
        advance_block(p.play, p.block, p.synth, p.instruments, &hooks);
    }
}

}  // namespace mus
}  // namespace ages
