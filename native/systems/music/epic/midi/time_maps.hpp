// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMidi/Private/HarmonixMidi/{TempoMap,BarMap}.cpp
//           and Public/HarmonixMidi/{TempoMap,BarMap,MidiConstants}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Tempo map (tick <-> milliseconds) and bar map (tick <-> bar and beat).
// Changes: host memory instead of UE containers, double instead of float,
// floor division for ticks before 0, inputs validated instead of asserted.
#ifndef AGES_MUSIC_EPIC_TIME_MAPS_HPP
#define AGES_MUSIC_EPIC_TIME_MAPS_HPP

#include <stdint.h>

#include "ages/ages_music.h"
#include "ages/core/array.hpp"

namespace ages {
namespace mus {

constexpr int32_t kDefaultUsPerQuarter = 500000; // 120 bpm
constexpr float kMinBpm = 10.0f;
constexpr float kMaxBpm = 960.0f;
constexpr int32_t kMaxNumerator = 64;
constexpr int32_t kMaxDenominator = 64;

inline float us_per_quarter_to_bpm(int32_t us) { return us <= 0 ? 0.0f : 60000000.0f / (float)us; }
inline int32_t bpm_to_us_per_quarter(float bpm) { return bpm > 0.0f ? (int32_t)(60000000.0f / bpm) : 0; }

struct TempoPoint {
    double ms;
    int32_t tick;
    int32_t us_per_quarter;
};

class TempoMap {
public:
    void init(Host host) { points_.init(host); }

    // Points arrive in tick order (120 bpm applies before the first). A point on
    // the same tick as the last one replaces it. False: out of order, tempo out of range, or
    // out of memory.
    bool add(int32_t tick, int32_t us_per_quarter);
    // Supply a tempo if the map is empty.
    bool finalize(int32_t us_per_quarter = kDefaultUsPerQuarter) { return !points_.empty() || add(0, us_per_quarter); }

    double tick_to_ms(double tick) const;
    double ms_to_tick(double ms) const;
    // Index of the point in force at `tick` (0 before the start), -1 if empty.
    int32_t index_at_tick(double tick) const;
    int32_t us_per_quarter_at(double tick) const;
    float bpm_at(double tick) const { return us_per_quarter_to_bpm(us_per_quarter_at(tick)); }

    uint32_t size() const { return points_.size(); }
    const TempoPoint& point(uint32_t i) const { return points_[i]; }

private:
    Array<TempoPoint> points_;
};

struct SignaturePoint {
    int32_t bar_index;  // 0 = the first bar of the song, count-in included
    int32_t beat_index; // beats before this point
    int32_t tick;
    int32_t numerator;
    int32_t denominator;
};

struct BarPosition {
    int32_t bar;    // as musicians count: bar_index + start_bar
    double beat;    // 1.0 = downbeat
    int32_t numerator;
    int32_t denominator;
    int32_t ticks_per_beat;
    int32_t ticks_per_bar;
    int32_t bar_tick; // tick of this bar's downbeat
};

class BarMap {
public:
    void init(Host host) { points_.init(host); }
    void set_start_bar(int32_t bar) { start_bar_ = bar; }
    int32_t start_bar() const { return start_bar_; }

    // Signatures arrive in bar order (4/4 applies before the first). A repeat of the
    // opening signature is accepted (some editors write it twice). False: another
    // signature on an occupied or earlier bar, a bad signature, or no memory.
    bool add_at_bar(int32_t bar_index, int32_t numerator, int32_t denominator);
    // The MIDI form: the signature applies to the bar that contains `tick`.
    bool add_at_tick(int32_t tick, int32_t numerator, int32_t denominator)
    {
        return add_at_bar(bar_index_at(tick), numerator, denominator);
    }
    // Supply a signature if the map is empty.
    bool finalize(int32_t numerator = 4, int32_t denominator = 4)
    {
        return !points_.empty() || add_at_bar(0, numerator, denominator);
    }

    BarPosition position(double tick) const;
    // `beat` is 1-based; values below 1 are read as 1.
    double tick_at(int32_t bar, double beat) const;

    uint32_t size() const { return points_.size(); }
    const SignaturePoint& point(uint32_t i) const { return points_[i]; }

private:
    int32_t bar_index_at(int32_t tick) const;
    SignaturePoint at_tick(double tick) const;
    SignaturePoint at_bar(int32_t bar_index) const;

    Array<SignaturePoint> points_;
    int32_t start_bar_ = 1;
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_EPIC_TIME_MAPS_HPP
