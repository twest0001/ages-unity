// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Interned strings: id = ages_name_id(text), so ids never depend on insertion order.
#ifndef AGES_PCG_STRINGS_HPP
#define AGES_PCG_STRINGS_HPP

#include "ages/core/hash_map.hpp"
#include "src/util.hpp"

namespace ages {
namespace pcg {

struct StringTable {
    explicit StringTable(ages::Host h);
    ~StringTable();
    StringTable(const StringTable&) = delete;

    // Thread-safe. Returns the id (0 is returned as 1 for the one string that
    // would hash to it). A hash collision keeps the first text.
    uint32_t intern(const char* utf8, uint32_t length);
    const char* find(uint32_t id) const;
    uint32_t size() const { return ids.size(); }
    uint32_t id_at(uint32_t i) const { return ids[i]; }  // sorted by id
    const char* text_at(uint32_t i) const { return texts[i]; }
    void clear();

    ages::Host host;
    ages::Array<uint32_t> ids;  // sorted
    ages::Array<char*> texts;   // parallel to ids
    mutable uint32_t lock = 0;

private:
    uint32_t lower_bound(uint32_t id) const;
};

}  // namespace pcg
}  // namespace ages

#endif
