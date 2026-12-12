// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The condition evaluator as our own code sees it. Implemented in
// epic/src/cond.cpp (derived), which alone knows the AGCQ layout.
#ifndef AGES_GPLAY_IFACE_COND_HPP
#define AGES_GPLAY_IFACE_COND_HPP

#include "ages/ages_gplay.h"
#include "ages/core/host.hpp"
#include "ages/tags_iface.hpp"
#include "src/text.hpp"

namespace ages {
namespace gplay {
namespace cond {

// What a validated query needs from the code that stores its states.
struct Query {
    uint32_t slot_count;
    uint32_t condition_count;
    uint32_t persistent_count;
    uint32_t dynamic_count;
    uint32_t read_mask;                          // slots any condition reads
    uint8_t slot_type[AGES_GPLAY_MAX_CONTEXT_SLOTS];       // AGES_GPLAY_VALUE_*
    uint8_t slot_persistent[AGES_GPLAY_MAX_CONTEXT_SLOTS]; // 0 or 1
    uint8_t slot_index[AGES_GPLAY_MAX_CONTEXT_SLOTS];      // among persistent or among dynamic slots
    uint32_t condition_slots[AGES_GPLAY_MAX_CONDITIONS];   // slots each condition reads
};

// One slot's value for an evaluation. type NONE: not available.
struct SlotValue {
    uint32_t type;
    uint32_t count;        // TAGS: ids at data
    const uint32_t* data;  // TAGS: tag ids in any order; else words
};

// Validates an AGCQ blob (4-byte aligned) and fills *out. With `issues`, writes
// one line per problem, warnings included.
ages_result parse(const uint8_t* blob, uint64_t size, Query* out, Text* issues);

// Evaluates a parsed query. slots has query.slot_count entries. item_cache has
// condition_count entries and query_cache one, all AGES_GPLAY_COND_*.
bool evaluate(const uint8_t* blob, const Query& query, const tags::Dictionary& dictionary,
              const SlotValue* slots, uint8_t* item_cache, uint8_t* query_cache);

void describe(const uint8_t* blob, const Query& query, const tags::Dictionary& dictionary, Text& text);

}  // namespace cond
}  // namespace gplay
}  // namespace ages

#endif
