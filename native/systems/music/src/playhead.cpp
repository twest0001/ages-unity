// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/playhead.hpp"

#include "src/quantize.hpp"

namespace ages {
namespace mus {
namespace {

constexpr int32_t kMetronomeDownbeat = 76;  // high wood block
constexpr int32_t kMetronomeBeat = 77;      // low wood block
constexpr int32_t kMetronomeVelocity = 100;
constexpr int32_t kNever = 0x7FFFFFFF;
constexpr int32_t kMaxSpanTicks = 1 << 17;

uint32_t first_at_or_after(const Array<SongMarker>& list, int32_t tick)
{
    uint32_t lo = 0, hi = list.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (list[mid].tick < tick) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

void marker_events(Output& out, const Array<SongMarker>& list, int32_t kind, int32_t from, int32_t to)
{
    for (uint32_t i = first_at_or_after(list, from); i < list.size() && list[i].tick < to; ++i)
        out.events.add(kind, i, out.frame(list[i].tick), list[i].tick, 0.0f, 0);
}

void beat(Output& out, int32_t tick, int32_t number, int32_t bar, bool downbeat)
{
    const uint32_t at = out.frame(tick);
    if (downbeat) out.events.add(AGES_MUS_EVENT_BAR, 0, at, tick, 0.0f, (uint64_t)(int64_t)bar);
    out.events.add(AGES_MUS_EVENT_BEAT, (uint32_t)number, at, tick, 0.0f, (uint64_t)(int64_t)bar);
    Playhead& head = out.head;
    if (!head.metronome_on) return;
    head.metronome_note = downbeat ? kMetronomeDownbeat : kMetronomeBeat;
    head.metronome_off_tick = tick + AGES_MUS_TICKS_PER_QUARTER / 8;
    out.sound(kMetronomeTrack, kMetronomeKey, head.metronome_note, kMetronomeVelocity, at);
}

// Beats, bars and pulses.
void grid_events(Output& out, const MidiSong& song, int32_t from, int32_t to)
{
    const Array<BeatPoint>& beats = song.beats;
    uint32_t next_beat = 0, hi = beats.size();
    while (next_beat < hi) {
        const uint32_t mid = next_beat + (hi - next_beat) / 2;
        if (beats[mid].tick < from) next_beat = mid + 1;
        else hi = mid;
    }
    const int32_t unit = out.head.pulse == AGES_MUS_QUANT_BEAT || out.head.pulse == AGES_MUS_QUANT_BAR
                             ? 0
                             : unit_ticks(out.head.pulse);
    for (int32_t tick = from; tick < to; ++tick) {
        if (out.head.metronome_off_tick <= tick) {
            if (out.synth) synth_note_off(out.synth, kMetronomeKey, out.frame(tick));
            out.head.metronome_off_tick = kNever;
        }
        const BarPosition p = song.bars.position((double)tick);
        const int32_t in_bar = tick - p.bar_tick;
        bool on_beat = false;
        if (beats.empty()) {
            if (p.ticks_per_beat > 0 && in_bar % p.ticks_per_beat == 0) {
                on_beat = true;
                beat(out, tick, in_bar / p.ticks_per_beat + 1, p.bar, in_bar == 0);
            }
        } else if (next_beat < beats.size() && beats[next_beat].tick == tick) {
            on_beat = true;
            uint32_t first = next_beat;
            while (first && beats[first].type != kBeatDownbeat) --first;
            beat(out, tick, (int32_t)(next_beat - first) + 1, p.bar, beats[next_beat].type == kBeatDownbeat);
            while (next_beat < beats.size() && beats[next_beat].tick == tick) ++next_beat;
        }
        if (unit > 0 ? in_bar % unit == 0
                     : (out.head.pulse == AGES_MUS_QUANT_BEAT && on_beat) ||
                           (out.head.pulse == AGES_MUS_QUANT_BAR && in_bar == 0)) {
            const uint32_t number = unit > 0 ? (uint32_t)(in_bar / unit)
                                    : out.head.pulse == AGES_MUS_QUANT_BEAT && p.ticks_per_beat > 0
                                        ? (uint32_t)(in_bar / p.ticks_per_beat)
                                        : 0u;
            out.events.add(AGES_MUS_EVENT_PULSE, number, out.frame(tick), tick, 0.0f, 0);
        }
    }
}

}  // namespace

void silence(Output& out, int32_t tick)
{
    Playhead& head = out.head;
    head.tracks.all_off(tick, out);
    for (uint32_t s = 0; s < AGES_MUS_MAX_SEQUENCES; ++s) head.slot[s].all_off(s, tick, out);
    if (head.metronome_off_tick != kNever) {
        if (out.synth) synth_note_off(out.synth, kMetronomeKey, out.frame(tick));
        head.metronome_off_tick = kNever;
    }
}

void jump(Output& out, int32_t tick)
{
    Playhead& head = out.head;
    const int32_t length = head.song ? head.song->length_ticks : 0;
    if (length > 0 && tick >= length) tick = length - 1;
    if (tick < 0) tick = 0;
    silence(out, tick);
    head.clock.seek(tick);
    if (head.song) head.tracks.seek(head.song->midi, tick);
}

void play_range(Output& out, int32_t from, int32_t to)
{
    if (from >= to || !out.head.song) return;
    Playhead& head = out.head;
    const MidiSong& song = head.song->midi;
    for (uint32_t i = 0; i < song.tempo.size(); ++i) {
        const TempoPoint& t = song.tempo.point(i);
        if (t.tick >= from && t.tick < to && head.clock.state().tempo_override <= 0.0f)
            out.events.add(AGES_MUS_EVENT_TEMPO, 0, out.frame(t.tick), t.tick,
                           us_per_quarter_to_bpm(t.us_per_quarter), 0);
    }
    for (uint32_t i = 0; i < song.bars.size(); ++i) {
        const SignaturePoint& s = song.bars.point(i);
        if (s.tick >= from && s.tick < to)
            out.events.add(AGES_MUS_EVENT_SIGNATURE, (uint32_t)s.numerator, out.frame(s.tick), s.tick, 0.0f,
                           (uint64_t)s.denominator);
    }
    marker_events(out, song.sections, AGES_MUS_EVENT_SECTION, from, to);
    marker_events(out, song.chords, AGES_MUS_EVENT_CHORD, from, to);
    marker_events(out, song.texts, AGES_MUS_EVENT_TEXT, from, to);
    grid_events(out, song, from, to);
    head.tracks.process(song, from, to, out);
    for (uint32_t s = 0; s < AGES_MUS_MAX_SEQUENCES; ++s)
        if (head.pattern[s]) head.slot[s].process(*head.pattern[s], s, from, to, out);
}

void advance_block(Playhead& head, BlockEvents& events, Synth* synth, const Instrument* const* instruments,
                   const BlockHooks* hooks)
{
    ClockSpan spans[kMaxSpans];
    const uint32_t count = head.clock.advance(spans);
    int32_t total = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (spans[i].kind == kSpanAdvance) total += spans[i].tick_count;

    Output out = {head, events, synth, instruments, 0, 0, total};
    for (uint32_t i = 0; i < count; ++i) {
        const ClockSpan& span = spans[i];
        out.first = span.first_tick;
        if (span.kind == kSpanLoop) {
            silence(out, span.first_tick);
            head.tracks.seek(head.song->midi, span.first_tick);
            events.add(AGES_MUS_EVENT_LOOP, 0, out.frame(span.first_tick), span.first_tick, 0.0f,
                       (uint64_t)(int64_t)span.first_tick);
            // Commands waiting at or past the loop end are reached here; any
            // due earlier was applied on the way.
            if (hooks && hooks->apply_due(hooks->user, kNever - 1, out.frame(span.first_tick))) break;
            continue;
        }
        int32_t from = span.first_tick;
        int32_t to = from + span.tick_count;
        const int32_t length = head.song->length_ticks;
        if (length > 0 && head.clock.state().loop_length == 0 && to > length) to = length;
        // Far more than a block can pass: only a damaged state blob gets here.
        if (to - from > kMaxSpanTicks) from = to - kMaxSpanTicks;
        bool dropped = false;
        while (from < to) {
            const int32_t due = hooks ? hooks->pending->next_due(to) : to;
            if (due > from) {
                play_range(out, from, due);
                from = due;
            }
            if (from >= to) break;
            if (hooks->apply_due(hooks->user, from, out.frame(from))) {
                dropped = true;
                break;
            }
        }
        if (dropped) break;
        out.done += span.tick_count;
    }

    const int32_t length = head.song ? head.song->length_ticks : 0; // a command may have taken it
    if (head.transport == AGES_MUS_TRANSPORT_PLAYING && length > 0 && head.clock.state().loop_length == 0 &&
        head.clock.next_tick() >= length) {
        out.total = 0;
        silence(out, length);
        head.transport = AGES_MUS_TRANSPORT_FINISHED;
        events.add(AGES_MUS_EVENT_END, 0, AGES_MUS_BLOCK_FRAMES - 1u, length, 0.0f, 0);
        events.add(AGES_MUS_EVENT_TRANSPORT, AGES_MUS_TRANSPORT_FINISHED, AGES_MUS_BLOCK_FRAMES - 1u, length,
                   0.0f, 0);
    }
}

}  // namespace mus
}  // namespace ages
