// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::HashMap64: open addressing (linear probing), uint64 -> uint32. Any key,
// including 0. There is deliberately no iteration: nothing may depend on hash order.
#ifndef AGES_CORE_HASH_MAP_HPP
#define AGES_CORE_HASH_MAP_HPP

#include "ages/core/array.hpp"

namespace ages {

class HashMap64 {
public:
    HashMap64() = default;
    explicit HashMap64(Host host) { init(host); }
    void init(Host host);
    void clear();  // keeps storage

    bool set(uint64_t key, uint32_t value);              // insert or overwrite; false = out of memory
    bool find(uint64_t key, uint32_t* out_value) const;  // out_value may be null
    bool erase(uint64_t key);                            // false if absent
    bool reserve(uint32_t count);
    uint32_t size() const { return size_; }

private:
    struct Slot {
        uint64_t key;
        uint32_t value;
        uint32_t used;
    };
    uint32_t find_slot(uint64_t key) const;  // slot holding key, or UINT32_MAX
    bool rehash(uint32_t capacity);

    Host host_;
    Array<Slot> slots_;
    uint32_t size_ = 0;
};

}  // namespace ages

#endif
