// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Per-world state of the layered ambience. LayerState, VoiceState and the
// queued commands are written to the state blob as they are (no implicit
// padding). Points are a host asset and are not saved.
#ifndef AGES_AM_AMBIENCE_STATE_HPP
#define AGES_AM_AMBIENCE_STATE_HPP

#include <stdint.h>

#include "ages/ages_audiomod.h"
#include "ages/core/array.hpp"
#include "ages/core/rng.hpp"

namespace ages {
namespace am {

constexpr uint32_t kLayerArmed = 1u;      /* the spawn timer runs */
constexpr uint32_t kLayerFirstSpawn = 2u; /* no spawn has been tried yet */
constexpr uint32_t kVoiceFading = 1u;     /* a FADE_OUT command was queued */
constexpr uint32_t kMaxAmbienceCommands = 1024u;
/* One layer record per palette entry of the active palettes. */
constexpr uint32_t kMaxAmbienceLayers = AGES_AM_MAX_PALETTES * AGES_AM_MAX_LAYERS;

struct LayerState {
    uint32_t palette_id;
    uint32_t entry; /* index within the palette */
    uint32_t layer_id;
    uint32_t flags;
    float timer; /* s until the next update */
    float volume, pitch, fade_in, fade_out; /* the palette entry's values */
};
static_assert(sizeof(LayerState) == 36, "state layout");

struct VoiceState {
    uint64_t id;
    uint32_t palette_id;
    uint32_t layer_id;
    ages_vec3 position; /* host units */
    float time_left;    /* duration limit; < 0 = none */
    float limit_fade;   /* fade out when the limit is reached */
    float stop_fade;    /* fade out when the palette stops */
    uint32_t entry;
    uint32_t flags;
};
static_assert(sizeof(VoiceState) == 48, "state layout");

struct AmbiencePoint {
    uint32_t tag;
    ages_vec3 position;
};

struct AmbienceState {
    Array<LayerState> layers;
    Array<VoiceState> voices;
    Array<ages_am_command> commands; /* not yet delivered */
    Array<AmbiencePoint> points;
    Rng rng;
    uint64_t next_voice;
};

inline void ambience_init(AmbienceState& a, Host host, uint32_t seed)
{
    a.layers.init(host);
    a.voices.init(host);
    a.commands.init(host);
    a.points.init(host);
    a.rng.seed((uint64_t(seed) << 32) | 0x414D4249u);
    a.next_voice = 1;
}

} // namespace am
} // namespace ages

#endif
