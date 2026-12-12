// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/strings.hpp"

#include <string.h>

namespace ages {
namespace pcg {

StringTable::StringTable(ages::Host h) : host(h), ids(h), texts(h) {}
StringTable::~StringTable() { clear(); }

void StringTable::clear()
{
    for (char* t : texts) host.free(t);
    ids.clear();
    texts.clear();
}

uint32_t StringTable::lower_bound(uint32_t id) const
{
    uint32_t lo = 0, hi = ids.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ids[mid] < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint32_t StringTable::intern(const char* utf8, uint32_t length)
{
    uint32_t id = 2166136261u;  // FNV-1a, as ages_name_id
    for (uint32_t i = 0; i < length; ++i) id = (id ^ uint8_t(utf8[i])) * 16777619u;
    if (id == 0) id = 1;
    SpinGuard guard(&lock);
    const uint32_t at = lower_bound(id);
    if (at < ids.size() && ids[at] == id) return id;
    char* copy = host.alloc<char>(uint64_t(length) + 1, AGES_MEM_STATE);
    if (!copy) return id;
    memcpy(copy, utf8, length);
    copy[length] = 0;
    if (!ids.insert(at, id)) {
        host.free(copy);
        return id;
    }
    if (!texts.insert(at, copy)) {
        ids.remove_at(at);
        host.free(copy);
    }
    return id;
}

const char* StringTable::find(uint32_t id) const
{
    SpinGuard guard(&lock);
    const uint32_t at = lower_bound(id);
    return at < ids.size() && ids[at] == id ? texts[at] : nullptr;
}

uint32_t Strings::intern(const char* utf8) const
{
    if (!utf8) return 0;
    if (!table) return ages_name_id(utf8);
    return table->intern(utf8, uint32_t(strlen(utf8)));
}

uint32_t Strings::intern(const char* utf8, uint32_t length) const
{
    if (!utf8) return 0;
    if (table) return table->intern(utf8, length);
    uint32_t id = 2166136261u;  // FNV-1a, as ages_name_id
    for (uint32_t i = 0; i < length; ++i) id = (id ^ uint8_t(utf8[i])) * 16777619u;
    return id ? id : 1;
}

const char* Strings::text(uint32_t id) const { return table ? table->find(id) : nullptr; }

}  // namespace pcg
}  // namespace ages
