// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What the MAIN side of a player needs from the render side.
#ifndef AGES_MUSIC_RENDER_HPP
#define AGES_MUSIC_RENDER_HPP

#include <stddef.h>

#include "src/player.hpp"

namespace ages {
namespace mus {

// Put `song` (may be null) into the player at tick 0. Takes over the caller's
// hold; the previous song's hold is the caller's to release.
void set_song(Player& player, Song* song);
// Rebuild `player.snapshot` from the playhead.
void update_snapshot(Player& player);
// Copy memory the audio thread writes, retrying while a render is in progress.
// False if no stable copy was had.
bool read_consistent(const Player& player, const void* from, void* to, size_t size);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_RENDER_HPP
