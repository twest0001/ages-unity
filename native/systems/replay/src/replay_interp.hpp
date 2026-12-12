// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_interp.hpp - sampling maths of the player (AGES own code, track R3).
//
// Pure functions, no libm calls except IEEE square root, built with -ffp-contract=off, so
// the same inputs give the same bits on every compiler and OS. Spec: DESIGN 7.5.
#ifndef AGES_REPLAY_INTERP_HPP
#define AGES_REPLAY_INTERP_HPP

#include "ages/ages_replay.h"

#include <stdint.h>

namespace ages {
namespace replay {

// Position of the playhead between the last applied frame (t0) and the next one (t1), in [0, 1].
float interp_alpha(uint64_t t0_us, uint64_t t1_us, uint64_t playhead_us);

// Position and scale lerp, rotation normalised lerp on the shortest arc. out may alias a.
void interp_transform(const ages_transform& a, const ages_transform& b, float alpha, ages_transform* out);

// Lane-wise float32 lerp of `size` bytes (a multiple of 4). Pointers need no alignment.
void interp_f32(const uint8_t* a, const uint8_t* b, float alpha, uint8_t* out, uint32_t size);

// One channel value: applies the channel's interp mode. next == nullptr (no later value, a
// teleport, or interpolation off) and AGES_REPLAY_INTERP_STEP copy cur.
void interp_value(uint32_t interp, const uint8_t* cur, const uint8_t* next, float alpha,
                  uint8_t* out, uint32_t size);

} // namespace replay
} // namespace ages

#endif // AGES_REPLAY_INTERP_HPP
