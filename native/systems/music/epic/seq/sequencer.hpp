// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMetasound/Private/HarmonixMetasound/Nodes/
//           {MidiPlayerNode,StepSequencePlayerNode,MidiStreamTransposerNode}.cpp and MidiOps/StuckNoteGuard.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Song tracks and step sequencer patterns played over ranges of ticks.
// Kept from the originals: every sounding note gets its note-off on seek, loop,
// stop or pattern change; a step ends one tick early unless the next step ties.
// Changes: plain copyable state (so a lookahead can run on a copy), a template
// sink instead of a MIDI stream. Step skip, extra octaves, velocity multiplier,
// blank-page options and note filters are not ported.
//
// Sink: note_on(track, key, note, velocity, tick), note_off(track, key, note,
// tick), bend(track, amount, tick). `track` is a synth track.
#ifndef AGES_MUSIC_EPIC_SEQUENCER_HPP
#define AGES_MUSIC_EPIC_SEQUENCER_HPP

#include <stdint.h>
#include <string.h>

#include "epic/midi/midi_reader.hpp"

namespace ages {
namespace mus {

constexpr uint32_t kFileKey = 0u;
constexpr uint32_t kLiveKey = 1u << 16;
constexpr uint32_t kPatternKey = 2u << 16;
constexpr uint32_t kMetronomeKey = 3u << 16;

// Plays the channel messages of the first AGES_MUS_MAX_TRACKS tracks of a song.
struct TrackPlayer {
    uint32_t cursor[AGES_MUS_MAX_TRACKS];    // next event, relative to the track's first
    uint8_t sounding[AGES_MUS_MAX_TRACKS][128]; // [authored note] = played note + 1
    int32_t transpose[AGES_MUS_MAX_TRACKS];
    int32_t transpose_all;

    void reset() { memset(this, 0, sizeof *this); }

    // The next process() starts at `tick`.
    void seek(const MidiSong& song, int32_t tick)
    {
        for (uint32_t t = 0; t < AGES_MUS_MAX_TRACKS; ++t) {
            cursor[t] = 0;
            if (t >= song.tracks.size()) continue;
            const MidiTrack& track = song.tracks[t];
            uint32_t lo = 0, hi = track.event_count;
            while (lo < hi) {
                const uint32_t mid = lo + (hi - lo) / 2;
                if (song.events[track.first_event + mid].tick < tick) lo = mid + 1;
                else hi = mid;
            }
            cursor[t] = lo;
        }
    }

    // Events with tick in [from, to). Calls must be contiguous or follow a seek().
    template <class Sink>
    void process(const MidiSong& song, int32_t from, int32_t to, Sink& sink)
    {
        const uint32_t count = song.tracks.size() < AGES_MUS_MAX_TRACKS ? song.tracks.size() : AGES_MUS_MAX_TRACKS;
        for (uint32_t t = 0; t < count; ++t) {
            const MidiTrack& track = song.tracks[t];
            while (cursor[t] < track.event_count) {
                const MidiEvent& e = song.events[track.first_event + cursor[t]];
                if (e.tick >= to) break;
                ++cursor[t];
                if (e.tick < from) continue;
                const uint8_t type = e.status & 0xF0u;
                const uint32_t note = e.data1 & 0x7Fu;
                if (type == 0x90 && e.data2) {
                    off(t, note, e.tick, sink);  // a retrigger ends the sounding note first
                    const int32_t played = (int32_t)note + transpose[t] + transpose_all;
                    if (played < 0 || played > 127) continue;
                    sounding[t][note] = (uint8_t)(played + 1);
                    sink.note_on(t, kFileKey | t << 8 | note, played, e.data2, e.tick);
                } else if (type == 0x80 || type == 0x90) {
                    off(t, note, e.tick, sink);
                } else if (type == 0xE0) {
                    const int32_t value = (int32_t)(e.data1 | e.data2 << 7) - 8192;
                    sink.bend(t, (float)value / 8192.0f, e.tick);
                } else if (type == 0xB0 && (e.data1 == 123 || e.data1 == 120)) {
                    for (uint32_t n = 0; n < 128; ++n) off(t, n, e.tick, sink);
                }
            }
        }
    }

    template <class Sink>
    void all_off(int32_t tick, Sink& sink)
    {
        for (uint32_t t = 0; t < AGES_MUS_MAX_TRACKS; ++t)
            for (uint32_t n = 0; n < 128; ++n) off(t, n, tick, sink);
    }

    // Forget the sounding notes without sending note-offs (the synth was silenced).
    void clear_sounding() { memset(sounding, 0, sizeof sounding); }

private:
    template <class Sink>
    void off(uint32_t t, uint32_t note, int32_t tick, Sink& sink)
    {
        if (!sounding[t][note]) return;
        sink.note_off(t, kFileKey | t << 8 | note, sounding[t][note] - 1, tick);
        sounding[t][note] = 0;
    }
};

// One step sequencer slot. The pattern itself is passed to every call.
struct StepSlot {
    uint64_t sounding_mask;                        // rows sounding
    uint8_t note[AGES_MUS_MAX_PATTERN_ROWS];       // what each of them played
    int32_t start_tick;                            // step 0
    uint32_t page;                                 // used without AUTO_PAGE

    void reset(int32_t start)
    {
        memset(this, 0, sizeof *this);
        start_tick = start;
    }

    template <class PatternT, class Sink>
    void process(const PatternT& pattern, uint32_t slot, int32_t from, int32_t to, Sink& sink)
    {
        const int32_t step = pattern.step_ticks;
        if (step <= 0) return;
        const bool loop = (pattern.flags & AGES_MUS_PATTERN_LOOP) != 0;
        const bool auto_page = (pattern.flags & AGES_MUS_PATTERN_AUTO_PAGE) != 0;
        const int32_t pages = auto_page ? (int32_t)pattern.page_count : 1;
        const int32_t steps = (int32_t)pattern.steps_per_page;
        const int32_t length = step * steps * pages;
        for (int32_t tick = from; tick < to; ++tick) {
            if (tick < start_tick) continue;
            int32_t rel = tick - start_tick;
            if (!loop && rel >= length) {
                all_off(slot, tick, sink);
                return;
            }
            rel %= length;
            const int32_t in_step = rel % step;
            if (in_step != 0 && in_step != step - 1) continue;
            const int32_t at = rel / step;
            const uint32_t current = auto_page ? (uint32_t)(at / steps) : page;
            const ages_mus_pattern_row* rows = pattern.rows.data() + current * pattern.row_count;
            if (in_step == 0) {
                for (uint32_t r = 0; r < pattern.row_count; ++r) {
                    const ages_mus_pattern_row& row = rows[r];
                    const uint64_t bit = 1ull << r;
                    if ((row.flags & AGES_MUS_ROW_MUTED) || !(row.on_mask >> (at % steps) & 1u) ||
                        (sounding_mask & bit))
                        continue;
                    sounding_mask |= bit;
                    note[r] = (uint8_t)row.note;
                    sink.note_on(kPatternTrack(slot), kPatternKey | slot << 8 | r, row.note, row.velocity, tick);
                }
            }
            if (in_step == step - 1 && sounding_mask) {
                // End the notes ahead of the next step unless it ties them over.
                const int32_t next = (at + 1) % (steps * pages);
                const uint32_t next_page = auto_page ? (uint32_t)(next / steps) : page;
                const ages_mus_pattern_row* ahead = pattern.rows.data() + next_page * pattern.row_count;
                for (uint32_t r = 0; r < pattern.row_count; ++r) {
                    if (!(sounding_mask >> r & 1u)) continue;
                    const uint32_t s = (uint32_t)(next % steps);
                    const bool tied = !(ahead[r].on_mask >> s & 1u) && (ahead[r].tie_mask >> s & 1u) &&
                                      (loop || next != 0);
                    if (!tied) off(slot, r, tick, sink);
                }
            }
        }
    }

    template <class Sink>
    void all_off(uint32_t slot, int32_t tick, Sink& sink)
    {
        for (uint32_t r = 0; r < AGES_MUS_MAX_PATTERN_ROWS; ++r)
            if (sounding_mask >> r & 1u) off(slot, r, tick, sink);
    }

private:
    static uint32_t kPatternTrack(uint32_t slot) { return AGES_MUS_MAX_TRACKS + slot; }

    template <class Sink>
    void off(uint32_t slot, uint32_t r, int32_t tick, Sink& sink)
    {
        sounding_mask &= ~(1ull << r);
        sink.note_off(kPatternTrack(slot), kPatternKey | slot << 8 | r, note[r], tick);
    }
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_EPIC_SEQUENCER_HPP
