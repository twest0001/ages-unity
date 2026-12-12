// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/core/hash_map.hpp"

namespace ages {

namespace {
// splitmix64 finaliser.
uint32_t hash_key(uint64_t k)
{
    k = (k ^ (k >> 30)) * 0xBF58476D1CE4E5B9ull;
    k = (k ^ (k >> 27)) * 0x94D049BB133111EBull;
    return uint32_t(k ^ (k >> 31));
}
}  // namespace

void HashMap64::init(Host host)
{
    host_ = host;
    slots_.init(host);
    size_ = 0;
}

void HashMap64::clear()
{
    for (Slot& s : slots_) s = Slot{};
    size_ = 0;
}

uint32_t HashMap64::find_slot(uint64_t key) const
{
    if (slots_.empty()) return UINT32_MAX;
    const uint32_t mask = slots_.size() - 1;
    for (uint32_t i = hash_key(key) & mask;; i = (i + 1) & mask) {
        if (!slots_[i].used) return UINT32_MAX;
        if (slots_[i].key == key) return i;
    }
}

bool HashMap64::rehash(uint32_t capacity)
{
    Array<Slot> bigger(host_);
    if (!bigger.resize(capacity)) return false;
    const uint32_t mask = capacity - 1;
    for (const Slot& s : slots_) {
        if (!s.used) continue;
        uint32_t i = hash_key(s.key) & mask;
        while (bigger[i].used) i = (i + 1) & mask;
        bigger[i] = s;
    }
    slots_.swap(bigger);
    return true;
}

bool HashMap64::reserve(uint32_t count)
{
    if (count > (1u << 29)) return false;
    uint32_t capacity = slots_.empty() ? 16 : slots_.size();
    while (uint64_t(count) * 10 > uint64_t(capacity) * 7) capacity *= 2;  // load <= 0.7
    return capacity == slots_.size() || rehash(capacity);
}

bool HashMap64::set(uint64_t key, uint32_t value)
{
    const uint32_t found = find_slot(key);
    if (found != UINT32_MAX) {
        slots_[found].value = value;
        return true;
    }
    if (!reserve(size_ + 1)) return false;
    const uint32_t mask = slots_.size() - 1;
    uint32_t i = hash_key(key) & mask;
    while (slots_[i].used) i = (i + 1) & mask;
    slots_[i] = Slot{key, value, 1};
    ++size_;
    return true;
}

bool HashMap64::find(uint64_t key, uint32_t* out_value) const
{
    const uint32_t i = find_slot(key);
    if (i == UINT32_MAX) return false;
    if (out_value) *out_value = slots_[i].value;
    return true;
}

// Backward-shift deletion: no tombstones.
bool HashMap64::erase(uint64_t key)
{
    uint32_t hole = find_slot(key);
    if (hole == UINT32_MAX) return false;
    const uint32_t mask = slots_.size() - 1;
    for (uint32_t i = (hole + 1) & mask; slots_[i].used; i = (i + 1) & mask) {
        const uint32_t home = hash_key(slots_[i].key) & mask;
        if (((i - home) & mask) >= ((i - hole) & mask)) {
            slots_[hole] = slots_[i];
            hole = i;
        }
    }
    slots_[hole] = Slot{};
    --size_;
    return true;
}

}  // namespace ages
