// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/quantize.hpp"

namespace ages {
namespace mus {

int32_t unit_ticks(int32_t quantize)
{
    constexpr int32_t q = AGES_MUS_TICKS_PER_QUARTER;
    switch (quantize) {
    case AGES_MUS_QUANT_32ND: return q / 8;
    case AGES_MUS_QUANT_16TH: return q / 4;
    case AGES_MUS_QUANT_8TH: return q / 2;
    case AGES_MUS_QUANT_QUARTER: return q;
    case AGES_MUS_QUANT_HALF: return q * 2;
    case AGES_MUS_QUANT_WHOLE: return q * 4;
    case AGES_MUS_QUANT_DOTTED_16TH: return q * 3 / 8;
    case AGES_MUS_QUANT_DOTTED_8TH: return q * 3 / 4;
    case AGES_MUS_QUANT_DOTTED_QUARTER: return q * 3 / 2;
    case AGES_MUS_QUANT_DOTTED_HALF: return q * 3;
    case AGES_MUS_QUANT_DOTTED_WHOLE: return q * 6;
    case AGES_MUS_QUANT_16TH_TRIPLET: return q / 6;
    case AGES_MUS_QUANT_8TH_TRIPLET: return q / 3;
    case AGES_MUS_QUANT_QUARTER_TRIPLET: return q * 2 / 3;
    case AGES_MUS_QUANT_HALF_TRIPLET: return q * 4 / 3;
    default: return 0;
    }
}

int32_t next_boundary(const MidiSong& song, int32_t quantize, int32_t tick)
{
    if (quantize == AGES_MUS_QUANT_SECTION) {
        for (const SongMarker& s : song.sections)
            if (s.tick >= tick) return s.tick;
        quantize = AGES_MUS_QUANT_BAR;
    }
    if (quantize == AGES_MUS_QUANT_BEAT && !song.beats.empty()) {
        uint32_t lo = 0, hi = song.beats.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (song.beats[mid].tick < tick) lo = mid + 1;
            else hi = mid;
        }
        if (lo < song.beats.size()) return song.beats[lo].tick;
    }
    const BarPosition p = song.bars.position((double)tick);
    int32_t unit;
    if (quantize == AGES_MUS_QUANT_BAR) unit = p.ticks_per_bar;
    else if (quantize == AGES_MUS_QUANT_BEAT) unit = p.ticks_per_beat;
    else unit = unit_ticks(quantize);
    if (unit <= 0) return tick;
    const int32_t in_bar = tick - p.bar_tick;
    int32_t into = (in_bar + unit - 1) / unit * unit;
    // A unit that does not divide the bar restarts at the next downbeat.
    if (into > p.ticks_per_bar) into = p.ticks_per_bar;
    return p.bar_tick + into;
}

}  // namespace mus
}  // namespace ages
