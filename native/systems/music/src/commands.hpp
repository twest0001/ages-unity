// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#ifndef AGES_MUSIC_COMMANDS_HPP
#define AGES_MUSIC_COMMANDS_HPP

#include <stdint.h>

#include "src/player.hpp"

namespace ages {
namespace mus {

// AUDIO: make `q` take effect at block frame `frame`, musical position `tick`.
// `mid_block` is true when the clock has already advanced past `tick`. Consumes
// q.asset. True if the position, song or transport changed.
bool apply_command(ages_plugin_ctx& ctx, Player& player, Queued& q, uint32_t frame, int32_t tick, bool mid_block);

// AUDIO: take new commands, apply those due and advance the block starting at
// player frame `block_start`.
void run_commands_and_clock(ages_plugin_ctx& ctx, Player& player, uint64_t block_start);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_COMMANDS_HPP
