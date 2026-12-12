// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/core/tag_table.hpp"

namespace ages {

void TagTable::init(Host host)
{
    host_ = host;
    defs_.init(host);
}

void TagTable::clear() { defs_.clear(); }

uint32_t TagTable::lower_bound(const Array<TagDef>& defs, uint32_t id) const
{
    uint32_t lo = 0, hi = defs.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (defs[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool TagTable::contains(uint32_t id) const
{
    const uint32_t i = lower_bound(defs_, id);
    return i < defs_.size() && defs_[i].id == id;
}

uint32_t TagTable::parent(uint32_t id) const
{
    const uint32_t i = lower_bound(defs_, id);
    return i < defs_.size() && defs_[i].id == id ? defs_[i].parent_id : 0u;
}

bool TagTable::matches(uint32_t tag, uint32_t query) const
{
    if (query == 0) return false;
    // The table is acyclic, so this ends.
    for (; tag != 0; tag = parent(tag))
        if (tag == query) return true;
    return false;
}

// Every chain must reach a root. `state` marks: 0 unvisited, 1 on the current
// chain, 2 known to end. Linear in the number of tags.
bool TagTable::acyclic(const Array<TagDef>& defs) const
{
    Array<uint8_t> state(host_, AGES_MEM_TEMP);
    Array<uint32_t> chain(host_, AGES_MEM_TEMP);
    if (!state.resize(defs.size()) || !chain.reserve(defs.size())) return false;
    for (uint32_t start = 0; start < defs.size(); ++start) {
        chain.clear();
        uint32_t i = start;
        while (state[i] == 0) {
            state[i] = 1;
            chain.push(i);
            const uint32_t up = defs[i].parent_id;
            if (up == 0) break;
            const uint32_t j = lower_bound(defs, up);
            if (j >= defs.size() || defs[j].id != up) break;
            if (state[j] == 1) return false;
            i = j;
        }
        for (uint32_t k : chain) state[k] = 2;
    }
    return true;
}

ages_result TagTable::define(const TagDef* defs, uint32_t count)
{
    if (!defs && count) return AGES_ERR_INVALID_ARG;
    Array<TagDef> next(host_);
    if (!next.append(defs_.data(), defs_.size())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t n = 0; n < count; ++n) {
        const TagDef def = defs[n];
        if (def.id == 0 || def.id == def.parent_id) return AGES_ERR_INVALID_ARG;
        const uint32_t i = lower_bound(next, def.id);
        if (i < next.size() && next[i].id == def.id) {
            if (next[i].parent_id != def.parent_id) return AGES_ERR_INVALID_ARG;
        } else if (!next.insert(i, def)) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    if (!acyclic(next)) return AGES_ERR_INVALID_ARG;
    defs_.swap(next);
    return AGES_OK;
}

bool TagTable::save(BlobWriter& w) const
{
    const uint32_t count = defs_.size();
    w.put(count);
    w.write(defs_.data(), uint64_t(count) * sizeof(TagDef));
    return w.ok();
}

ages_result TagTable::load(BlobReader& r)
{
    defs_.clear();
    uint32_t count = 0;
    if (r.get(&count) < 0) return AGES_ERR_CORRUPT_DATA;
    ages_result res = r.read_array(&defs_, count);
    if (res >= 0) {
        for (uint32_t i = 0; i < count && res >= 0; ++i) {
            if (defs_[i].id == 0 || (i && defs_[i - 1].id >= defs_[i].id)) res = AGES_ERR_CORRUPT_DATA;
        }
        if (res >= 0 && !acyclic(defs_)) res = AGES_ERR_CORRUPT_DATA;
    }
    if (res < 0) defs_.clear();
    return res;
}

}  // namespace ages
