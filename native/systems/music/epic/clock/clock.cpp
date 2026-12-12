// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMetasound/Private/HarmonixMetasound/DataTypes/MidiClock.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/clock/clock.hpp"

namespace ages {
namespace mus {
namespace {

int32_t round_tick(double tick)
{
    if (!(tick > -(double)kMaxTick)) return -kMaxTick; // also NaN
    if (tick >= (double)kMaxTick) return kMaxTick;
    const double shifted = tick + 0.5;
    int32_t n = (int32_t)shifted;
    if ((double)n > shifted) --n;
    return n;
}

}  // namespace

void Clock::init(const TempoMap* tempo, uint32_t sample_rate)
{
    tempo_ = tempo;
    sample_rate_ = (double)sample_rate;
    state_ = ClockState{0.0, 1.0f, 0.0f, 0, 0, 0};
}

double Clock::units_of(int32_t tick) const
{
    if (state_.tempo_override > 0.0f) return (double)tick;
    return tempo_->tick_to_ms((double)tick) * sample_rate_ / 1000.0;
}

double Clock::tick_of(double units) const
{
    if (state_.tempo_override > 0.0f) return units;
    return tempo_->ms_to_tick(units * 1000.0 / sample_rate_);
}

float Clock::bpm() const
{
    if (state_.tempo_override > 0.0f) return state_.tempo_override;
    return tempo_ ? tempo_->bpm_at((double)state_.next_tick) : 0.0f;
}

void Clock::set_speed(float speed)
{
    if (!(speed >= kMinSpeed)) speed = kMinSpeed; // also NaN
    if (speed > kMaxSpeed) speed = kMaxSpeed;
    state_.speed = speed;
}

void Clock::set_tempo(float bpm)
{
    if (!(bpm > 0.0f)) bpm = 0.0f;
    else if (bpm < kMinBpm) bpm = kMinBpm;
    else if (bpm > kMaxBpm) bpm = kMaxBpm;
    if (!tempo_) {
        state_.tempo_override = bpm;
        return;
    }
    // Carry the position across a change of units.
    const double tick = tick_of(state_.position);
    state_.tempo_override = bpm;
    state_.position = bpm > 0.0f ? tick : tempo_->tick_to_ms(tick) * sample_rate_ / 1000.0;
}

bool Clock::set_loop(int32_t first, int32_t length)
{
    if (length == 0) {
        state_.loop_first = state_.loop_length = 0;
        return true;
    }
    if (first < 0 || length < kMinLoopTicks || first > kMaxTick || length > kMaxTick - first) return false;
    state_.loop_first = first;
    state_.loop_length = length;
    return true;
}

void Clock::seek(int32_t tick)
{
    if (tick > kMaxTick) tick = kMaxTick;
    if (tick < -kMaxTick) tick = -kMaxTick;
    state_.next_tick = tick;
    if (tempo_) state_.position = units_of(tick);
}

uint32_t Clock::advance(ClockSpan* spans)
{
    if (!tempo_) return 0;
    const double frames = (double)AGES_MUS_BLOCK_FRAMES * (double)state_.speed;
    if (state_.tempo_override > 0.0f)
        state_.position += frames * (double)state_.tempo_override * (double)AGES_MUS_TICKS_PER_QUARTER /
                           (60.0 * sample_rate_);
    else
        state_.position += frames;

    uint32_t count = 0;
    int32_t to = round_tick(tick_of(state_.position));
    const int32_t length = state_.loop_length;
    const int32_t first = state_.loop_first;
    const int32_t end = first + length;

    if (length > 0 && to >= end) {
        const double start_units = units_of(first);
        const double loop_units = units_of(end) - start_units;
        double rest = 0.0; // a loop set behind the play position just jumps back
        if (state_.next_tick <= end) {
            if (end > state_.next_tick)
                spans[count++] = ClockSpan{kSpanAdvance, state_.next_tick, end - state_.next_tick};
            rest = state_.position - units_of(end);
            if (rest < 0.0) rest = 0.0;
        }
        spans[count++] = ClockSpan{kSpanLoop, first, length};
        // Leave room for one more advance and loop plus the tail.
        while (loop_units > 0.0 && rest >= loop_units && count + 3 <= kMaxSpans) {
            spans[count++] = ClockSpan{kSpanAdvance, first, length};
            spans[count++] = ClockSpan{kSpanLoop, first, length};
            rest -= loop_units;
        }
        if (rest >= loop_units) rest = 0.0;
        state_.position = start_units + rest;
        to = round_tick(tick_of(state_.position));
        if (to > end - 1) to = end - 1;
        if (to > first) spans[count++] = ClockSpan{kSpanAdvance, first, to - first};
        state_.next_tick = to > first ? to : first;
        return count;
    }

    if (to > state_.next_tick) {
        spans[count++] = ClockSpan{kSpanAdvance, state_.next_tick, to - state_.next_tick};
        state_.next_tick = to;
    }
    return count;
}

}  // namespace mus
}  // namespace ages
