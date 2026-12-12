// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The musical half of a player: clock, sources and the events of one block. It
// is plain data, so player_lookahead can run a copy of it without a synth.
#ifndef AGES_MUSIC_PLAYHEAD_HPP
#define AGES_MUSIC_PLAYHEAD_HPP

#include <stdint.h>

#include "epic/clock/clock.hpp"
#include "epic/seq/sequencer.hpp"
#include "src/context.hpp"
#include "src/patterns.hpp"
#include "src/synth.h"

namespace ages {
namespace mus {

constexpr uint32_t kBlockEvents = 256;

struct BlockEvents {
    ages_mus_event items[kBlockEvents];
    uint32_t count;
    uint32_t dropped;

    void add(int32_t kind, uint32_t index, uint32_t frame, int32_t tick, float value, uint64_t bits,
             uint32_t tag = 0)
    {
        if (count == kBlockEvents) {
            ++dropped;
            return;
        }
        // Kept sorted by frame; equal frames stay in emission order.
        uint32_t i = count++;
        while (i && items[i - 1].frame > frame) {
            items[i] = items[i - 1];
            --i;
        }
        items[i] = ages_mus_event{kind, index, frame, tag, tick, value, bits};
    }
};

struct Playhead {
    Song* song;
    Clock clock;
    int32_t transport;   // AGES_MUS_TRANSPORT_*
    int32_t pulse;       // AGES_MUS_QUANT_*, 0 = off
    int32_t metronome_on;
    int32_t metronome_off_tick; // INT32_MAX when silent
    int32_t metronome_note;
    TrackPlayer tracks;
    Pattern* pattern[AGES_MUS_MAX_SEQUENCES];
    StepSlot slot[AGES_MUS_MAX_SEQUENCES];
};

// A quantized or future command waiting on the audio side.
struct Queued {
    ages_mus_command cmd;
    void* asset;         // held Song, Pattern, Instrument or Sample, by cmd.kind
    int32_t due;         // tick, valid when scheduled
    int32_t scheduled;
};

// Turns the playhead's notes and markers into block events and, when there is a
// synth, into sound.
struct Output {
    Playhead& head;
    BlockEvents& events;
    Synth* synth;                          // null in lookahead
    const Instrument* const* instruments;  // [kSynthTracks], null without a synth
    // Maps ticks to frames: frame = (done + tick - first) * 128 / total.
    int32_t first;
    int32_t done;
    int32_t total;

    uint32_t frame(int32_t tick) const
    {
        if (total <= 0) return 0;
        int64_t at = ((int64_t)done + tick - first) * (int64_t)AGES_MUS_BLOCK_FRAMES / total;
        if (at < 0) at = 0;
        return at < (int64_t)AGES_MUS_BLOCK_FRAMES ? (uint32_t)at : AGES_MUS_BLOCK_FRAMES - 1u;
    }
    void sound(uint32_t track, uint32_t key, int32_t note, int32_t velocity, uint32_t offset)
    {
        if (synth && instruments[track])
            synth_note_on(synth, instruments[track],
                          NoteOn{key, track, note, velocity, offset, head.clock.bpm()});
    }
    void note_on(uint32_t track, uint32_t key, int32_t note, int32_t velocity, int32_t tick)
    {
        const uint32_t at = frame(tick);
        events.add(AGES_MUS_EVENT_NOTE_ON, track, at, tick, (float)velocity, (uint64_t)note);
        sound(track, key, note, velocity, at);
    }
    void note_off(uint32_t track, uint32_t key, int32_t note, int32_t tick)
    {
        const uint32_t at = frame(tick);
        events.add(AGES_MUS_EVENT_NOTE_OFF, track, at, tick, 0.0f, (uint64_t)note);
        if (synth) synth_note_off(synth, key, at);
    }
    void bend(uint32_t track, float amount, int32_t)
    {
        if (synth) synth_pitch_bend(synth, track, amount);
    }
};

// Note-offs for everything the playhead has sounding (stop, seek, loop).
void silence(Output& out, int32_t tick);
// Move to `tick` (clamped into the song) with notes ended and cursors reset.
void jump(Output& out, int32_t tick);
// Notes, patterns, metronome and marker events of ticks [from, to).
void play_range(Output& out, int32_t from, int32_t to);

// Commands that fall due inside a block (the audio player; lookahead passes null).
class Pending {
public:
    Queued* items;
    uint32_t count;

    // The smallest scheduled due tick below `limit`, else `limit`.
    int32_t next_due(int32_t limit) const
    {
        int32_t due = limit;
        for (uint32_t i = 0; i < count; ++i)
            if (items[i].scheduled && items[i].due < due) due = items[i].due;
        return due;
    }
};

struct BlockHooks {
    Pending* pending;
    // Apply every scheduled command with due <= `due` at block frame `frame`.
    // True: the position, song or transport changed (the hook has left the clock
    // where it should be), so the rest of the block is dropped.
    bool (*apply_due)(void* user, int32_t due, uint32_t frame);
    void* user;
};

// Advance one block while playing: clock, commands due, sources, song end.
void advance_block(Playhead& head, BlockEvents& events, Synth* synth, const Instrument* const* instruments,
                   const BlockHooks* hooks);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_PLAYHEAD_HPP
