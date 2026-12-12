// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What a registered sample and instrument hold (the sampler's view of the bank).
#ifndef AGES_MUSIC_BANK_HPP
#define AGES_MUSIC_BANK_HPP

#include "ages/core/array.hpp"
#include "ages/core/host.hpp"
#include "src/synth.h"

namespace ages {
namespace mus {

struct Sample {
    uint64_t id;
    uint32_t holds;      // atomic
    const void* frames;  // interleaved, float or int16
    void* owned;         // our copy, null with RETAIN
    uint64_t frame_count;
    uint32_t channels;
    uint32_t sample_rate;
    int32_t format;

    float read(uint64_t frame, uint32_t channel) const
    {
        const uint64_t i = frame * channels + (channel < channels ? channel : 0u);
        return format == AGES_MUS_PCM_S16 ? (float)static_cast<const int16_t*>(frames)[i] * (1.0f / 32768.0f)
                                          : static_cast<const float*>(frames)[i];
    }
    // Linear interpolation at `pos` in [0, frame_count).
    float at(double pos, uint32_t channel, uint64_t next) const
    {
        const uint64_t i = (uint64_t)pos;
        const float t = (float)(pos - (double)i);
        const float a = read(i, channel);
        return a + (read(next, channel) - a) * t;
    }
};

struct Instrument {
    uint64_t id;
    uint32_t holds;  // atomic
    ages_mus_instrument_desc desc;  // desc.zones is not used
    ages_mus_zone* zones;
    const Sample** samples;         // [desc.zone_count], held
};

const Instrument* bank_find_instrument(const Bank* bank, uint64_t id);
const Sample* bank_find_sample(const Bank* bank, uint64_t id);

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_BANK_HPP
