// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Musical units in ticks and the next boundary of a unit.
#ifndef AGES_MUSIC_QUANTIZE_HPP
#define AGES_MUSIC_QUANTIZE_HPP

#include <stdint.h>

#include "epic/midi/midi_reader.hpp"

namespace ages {
namespace mus {

// Length of a fixed note unit (AGES_MUS_QUANT_32ND .. HALF_TRIPLET) in ticks,
// 0 for anything else.
int32_t unit_ticks(int32_t quantize);

// The first boundary of `quantize` at or after `tick`. Bars, beats and note
// units count from bar downbeats. SECTION: the next section start, or the next
// bar when there is none. NONE and unknown values give `tick`.
int32_t next_boundary(const MidiSong& song, int32_t quantize, int32_t tick);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_QUANTIZE_HPP
