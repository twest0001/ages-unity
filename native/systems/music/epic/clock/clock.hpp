// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMetasound/Private/HarmonixMetasound/DataTypes/MidiClock.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The music clock: one 128-frame block of musical time at a time, as spans of
// ticks. Changes: plain data; a tempo override advances in ticks instead of
// through an alternate tempo map; the loop is taken when the end tick is
// reached; the position stays unrounded across a loop. Transport, external
// driving clocks and tempo or signature events are left to the player.
#ifndef AGES_MUSIC_EPIC_CLOCK_HPP
#define AGES_MUSIC_EPIC_CLOCK_HPP

#include <stdint.h>

#include "epic/midi/midi_reader.hpp"

namespace ages {
namespace mus {

constexpr int32_t kMinLoopTicks = AGES_MUS_TICKS_PER_QUARTER / 4; // a 16th note
constexpr float kMinSpeed = 1.0f / 64.0f;
constexpr float kMaxSpeed = 16.0f;
constexpr uint32_t kMaxSpans = 64;

constexpr int32_t kSpanAdvance = 0; // ticks [first_tick, first_tick + tick_count) were passed
constexpr int32_t kSpanLoop = 1;    // jumped back to first_tick; tick_count = loop length

struct ClockSpan {
    int32_t kind;
    int32_t first_tick;
    int32_t tick_count;
};

// Everything that changes while playing, for the state blob.
struct ClockState {
    double position;      // musical frames, or ticks while the tempo is overridden
    float speed;
    float tempo_override; // bpm, 0 = the song's tempo map
    int32_t next_tick;    // first tick not yet passed
    int32_t loop_first;
    int32_t loop_length;  // 0 = no loop
};

class Clock {
public:
    // `tempo` outlives the clock (the player holds the song). Resets to tick 0.
    void init(const TempoMap* tempo, uint32_t sample_rate);

    void set_speed(float speed);
    void set_tempo(float bpm);                       // 0 = follow the tempo map
    bool set_loop(int32_t first, int32_t length);    // length 0 clears
    void seek(int32_t tick);

    // Advance one block of AGES_MUS_BLOCK_FRAMES while playing; returns the
    // number of spans written (at most kMaxSpans, 0 if no tick was reached).
    uint32_t advance(ClockSpan* spans);

    int32_t next_tick() const { return state_.next_tick; }
    float speed() const { return state_.speed; }
    float bpm() const;
    const ClockState& state() const { return state_; }
    void set_state(const ClockState& state) { state_ = state; }

private:
    // "Units" are musical frames on the tempo map and ticks with an override.
    double units_of(int32_t tick) const;
    double tick_of(double units) const;

    const TempoMap* tempo_ = nullptr;
    double sample_rate_ = 48000.0;
    ClockState state_ = {0.0, 1.0f, 0.0f, 0, 0, 0};
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_EPIC_CLOCK_HPP
