// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Harmonix/Source/HarmonixMidi/Private/HarmonixMidi/{TempoMap,BarMap}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/midi/time_maps.hpp"

namespace ages {
namespace mus {
namespace {

constexpr int32_t kTpq = AGES_MUS_TICKS_PER_QUARTER;

int32_t ticks_per_beat(const SignaturePoint& p) { return kTpq * 4 / p.denominator; }
int32_t ticks_per_bar(const SignaturePoint& p) { return p.numerator * ticks_per_beat(p); }

// floor(a / b) for b > 0, without libm. `a` is within the tick range of a song.
int64_t floor_div(double a, int32_t b)
{
    const double q = a / (double)b;
    int64_t n = (int64_t)q;
    if ((double)n > q) --n;
    return n;
}

}  // namespace

// ---- tempo ------------------------------------------------------------------

bool TempoMap::add(int32_t tick, int32_t us_per_quarter)
{
    const float bpm = us_per_quarter_to_bpm(us_per_quarter);
    // Half a bpm of slack: whole microseconds round the limits.
    if (bpm < kMinBpm - 0.5f || bpm > kMaxBpm + 0.5f) return false;
    if (tick < 0) return false;
    if (points_.empty()) {
        if (tick == 0) return points_.push(TempoPoint{0.0, 0, us_per_quarter});
        if (!points_.push(TempoPoint{0.0, 0, kDefaultUsPerQuarter})) return false;
    }
    if (tick < points_.back().tick) return false;
    if (tick == points_.back().tick) {
        points_.back().us_per_quarter = us_per_quarter;
        return true;
    }
    const double ms = tick_to_ms((double)tick);
    return points_.push(TempoPoint{ms, tick, us_per_quarter});
}

int32_t TempoMap::index_at_tick(double tick) const
{
    if (points_.empty()) return -1;
    uint32_t lo = 0, hi = points_.size(); // first point after `tick`
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if ((double)points_[mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    return lo == 0 ? 0 : (int32_t)lo - 1;
}

int32_t TempoMap::us_per_quarter_at(double tick) const
{
    const int32_t i = index_at_tick(tick);
    return i < 0 ? kDefaultUsPerQuarter : points_[(uint32_t)i].us_per_quarter;
}

double TempoMap::tick_to_ms(double tick) const
{
    const int32_t i = index_at_tick(tick);
    if (i < 0 || tick == 0.0) return 0.0;
    const TempoPoint& p = points_[(uint32_t)i];
    const double ms_per_tick = (double)p.us_per_quarter / ((double)kTpq * 1000.0);
    return p.ms + (tick - (double)p.tick) * ms_per_tick;
}

double TempoMap::ms_to_tick(double ms) const
{
    if (points_.empty() || ms == 0.0) return 0.0;
    uint32_t lo = 0, hi = points_.size(); // first point after `ms`
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (points_[mid].ms <= ms) lo = mid + 1;
        else hi = mid;
    }
    const TempoPoint& p = points_[lo == 0 ? 0 : lo - 1];
    return (double)p.tick + (ms - p.ms) * 1000.0 / (double)p.us_per_quarter * (double)kTpq;
}

// ---- bars -------------------------------------------------------------------

bool BarMap::add_at_bar(int32_t bar_index, int32_t numerator, int32_t denominator)
{
    if (numerator < 1 || numerator > kMaxNumerator || denominator < 1 || denominator > kMaxDenominator ||
        (denominator & (denominator - 1)) != 0)
        return false;
    if (bar_index < 0) bar_index = 0;
    if (bar_index == 0) {
        if (!points_.empty()) {
            const SignaturePoint& first = points_[0];
            return first.bar_index == 0 && first.numerator == numerator && first.denominator == denominator;
        }
        return points_.push(SignaturePoint{0, 0, 0, numerator, denominator});
    }
    // A first signature after bar 0 follows an implied 4/4.
    if (points_.empty() && !points_.push(SignaturePoint{0, 0, 0, 4, 4})) return false;
    const SignaturePoint last = points_.back();
    const int64_t bars = (int64_t)bar_index - last.bar_index;
    if (bars <= 0) return false;
    const int64_t tick = last.tick + bars * ticks_per_bar(last);
    const int64_t beat = last.beat_index + bars * last.numerator;
    if (tick > INT32_MAX || beat > INT32_MAX) return false;
    return points_.push(SignaturePoint{bar_index, (int32_t)beat, (int32_t)tick, numerator, denominator});
}

SignaturePoint BarMap::at_tick(double tick) const
{
    if (points_.empty()) return SignaturePoint{0, 0, 0, 4, 4};
    uint32_t lo = 0, hi = points_.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if ((double)points_[mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    return points_[lo == 0 ? 0 : lo - 1];
}

SignaturePoint BarMap::at_bar(int32_t bar_index) const
{
    if (points_.empty()) return SignaturePoint{0, 0, 0, 4, 4};
    uint32_t lo = 0, hi = points_.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (points_[mid].bar_index <= bar_index) lo = mid + 1;
        else hi = mid;
    }
    return points_[lo == 0 ? 0 : lo - 1];
}

int32_t BarMap::bar_index_at(int32_t tick) const
{
    const SignaturePoint p = at_tick((double)tick);
    return (int32_t)(p.bar_index + floor_div((double)tick - p.tick, ticks_per_bar(p)));
}

BarPosition BarMap::position(double tick) const
{
    const SignaturePoint p = at_tick(tick);
    const int32_t per_beat = ticks_per_beat(p);
    const int32_t per_bar = ticks_per_bar(p);
    const int64_t bars = floor_div(tick - p.tick, per_bar);
    const int64_t bar_tick = p.tick + bars * per_bar;

    BarPosition out;
    out.bar = (int32_t)(p.bar_index + bars) + start_bar_;
    out.beat = (tick - (double)bar_tick) / (double)per_beat + 1.0;
    out.numerator = p.numerator;
    out.denominator = p.denominator;
    out.ticks_per_beat = per_beat;
    out.ticks_per_bar = per_bar;
    out.bar_tick = (int32_t)bar_tick;
    return out;
}

double BarMap::tick_at(int32_t bar, double beat) const
{
    if (!(beat >= 1.0)) beat = 1.0; // also catches NaN
    const int32_t bar_index = bar - start_bar_;
    const SignaturePoint p = at_bar(bar_index);
    return (double)p.tick + (double)((int64_t)bar_index - p.bar_index) * ticks_per_bar(p) +
           (beat - 1.0) * ticks_per_beat(p);
}

}  // namespace mus
}  // namespace ages
