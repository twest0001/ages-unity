// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Seeded mutations shared by the two fuzz tests.
#pragma once

#include "ages/core/rng.hpp"
#include "systems/ability/tests/arena_support.hpp"

namespace abt {

// A few random edits: bit flips, boundary words (counts, offsets, floats) and,
// when `resize` is set, truncation or growth.
inline Bytes mutate(const Bytes& seed, ages::Rng& rng, size_t keep_prefix, bool resize)
{
    static const uint32_t words[] = {0u,          1u,          2u,          7u,          8u,          16u,
                                     255u,        256u,        0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0xFFFFFFF8u,
                                     0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x3F800000u, 0x00010000u, 0x41200000u};
    Bytes b = seed;
    const uint32_t edits = 1 + rng.next_below(4);
    for (uint32_t e = 0; e < edits && b.size() > keep_prefix + 4; ++e) {
        const size_t at = keep_prefix + rng.next_below(uint32_t(b.size() - keep_prefix - 3));
        switch (rng.next_below(resize ? 6 : 4)) {
        case 0: b[at] ^= uint8_t(1u << rng.next_below(8)); break;
        case 1: b[at] = uint8_t(rng.next()); break;
        case 2: {
            const uint32_t w = words[rng.next_below(uint32_t(sizeof words / 4))];
            memcpy(&b[at & ~size_t(3)], &w, 4);
            break;
        }
        case 3: {  // swap in a word from elsewhere (a valid id in the wrong place)
            const size_t from = rng.next_below(uint32_t(b.size() - 3)) & ~size_t(3);
            memcpy(&b[at & ~size_t(3)], &b[from], 4);
            break;
        }
        case 4: b.resize(at); break;
        default: b.insert(b.end(), 8 * (1 + rng.next_below(4)), uint8_t(rng.next())); break;
        }
    }
    return b;
}

inline bool refusal(ages_result r)
{
    return r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION || r == AGES_ERR_INVALID_ARG;
}

}  // namespace abt
