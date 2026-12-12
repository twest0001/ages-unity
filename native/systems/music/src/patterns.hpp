// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Registered step sequencer patterns.
#ifndef AGES_MUSIC_PATTERNS_HPP
#define AGES_MUSIC_PATTERNS_HPP

#include "ages/ages_music.h"
#include "ages/core/array.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace mus {

struct Pattern {
    uint64_t id = 0;
    uint32_t holds = 0;  // atomic: released on the audio thread
    uint32_t row_count = 0;
    uint32_t page_count = 0;
    uint32_t steps_per_page = 0;
    int32_t step_ticks = 0;
    uint32_t flags = 0;  // AGES_MUS_PATTERN_*
    Array<ages_mus_pattern_row> rows;  // [page_count * row_count], page by page
};

class PatternRegistry {
public:
    void init(Host host);
    void shutdown();
    ages_result add(uint64_t id, const ages_mus_pattern_desc& desc);  // MAIN
    ages_result remove(uint64_t id);                                  // MAIN
    Pattern* find(uint64_t id) const;                                 // null if unknown

private:
    Host host_;
    Array<Pattern*> patterns_;
};

}  // namespace mus
}  // namespace ages

#endif  // AGES_MUSIC_PATTERNS_HPP
