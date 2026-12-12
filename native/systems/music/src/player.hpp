// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One player: command queue, playhead, synth, surplus audio and the state
// snapshot. MAIN owns the queue tail; AUDIO owns everything else; READ calls see
// the playhead and snapshot through a sequence lock.
#ifndef AGES_MUSIC_PLAYER_HPP
#define AGES_MUSIC_PLAYER_HPP

#include <stdint.h>

#include "src/playhead.hpp"

namespace ages {
namespace mus {

struct Player {
    // Fixed at create.
    uint64_t handle;
    uint64_t user;
    uint64_t seed;
    uint32_t sample_rate;
    uint32_t max_voices;
    uint32_t capacity;   // commands the queue accepts
    uint32_t ring_size;  // power of two >= capacity
    Queued* ring;
    Synth* synth;
    void* synth_memory;

    // Single producer (MAIN), single consumer (AUDIO).
    uint32_t head;
    uint32_t tail;

    // Odd while a render is changing the player.
    uint32_t seq;

    Playhead play;
    ages_mus_player_state snapshot;

    // AUDIO only.
    Queued pending[AGES_MUS_MAX_PENDING];
    uint32_t pending_count;
    uint32_t lost;       // commands or events dropped since the last report
    const Instrument* instruments[kSynthTracks];
    const Sample* stems[AGES_MUS_MAX_STEMS];
    float track_gain[AGES_MUS_MAX_TRACKS];
    uint8_t muted[AGES_MUS_MAX_TRACKS];
    float master;
    float master_step;   // per frame
    float master_target;

    uint64_t frames;     // frames output
    BlockEvents block;
    float audio[2 * AGES_MUS_BLOCK_FRAMES];
    uint32_t used;       // frames of `audio` already output; BLOCK_FRAMES = none left
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_PLAYER_HPP
