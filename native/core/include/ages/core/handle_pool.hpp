// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::HandlePool: the 64-bit ids of ages_abi.h (low 32 bits = slot index + 1,
// high 32 bits = generation). It stores no payload: keep side arrays sized
// slot_count() and indexed by HandlePool::index(id).
#ifndef AGES_CORE_HANDLE_POOL_HPP
#define AGES_CORE_HANDLE_POOL_HPP

#include "ages/core/blob.hpp"

namespace ages {

class HandlePool {
public:
    static constexpr uint32_t kDefaultMaxSlots = 1u << 24;

    HandlePool() = default;
    explicit HandlePool(Host host, uint32_t max_slots = kDefaultMaxSlots, bool ordered = true)
    {
        init(host, max_slots, ordered);
    }

    // `ordered` false: no id_at / index_at (they must not be called), and alloc
    // and free are O(1) instead of shifting the sorted list of live ids.
    void init(Host host, uint32_t max_slots = kDefaultMaxSlots, bool ordered = true);
    // Back to a pristine pool (old ids may be handed out again). Keeps storage.
    void clear();

    uint64_t alloc();           // AGES_NULL_ID when out of memory or full
    bool free(uint64_t id);     // false for a null, stale or foreign id
    bool valid(uint64_t id) const;

    static uint32_t index(uint64_t id) { return uint32_t(id) - 1u; }
    static uint32_t generation(uint64_t id) { return uint32_t(id >> 32); }

    uint32_t size() const { return live_; }               // live ids
    bool ordered() const { return ordered_; }
    uint32_t slot_count() const { return gen_.size(); }   // highest index ever used + 1

    // Dense iteration for 0 <= i < size(), in id order: ascending slot index
    // (the low 32 bits). O(1); safe from concurrent readers. Ordered pools only.
    uint64_t id_at(uint32_t i) const { return make_id(dense_[i]); }
    uint32_t index_at(uint32_t i) const { return dense_[i]; }

    // The current id of a live slot, or AGES_NULL_ID.
    uint64_t id_of_index(uint32_t index) const
    {
        return index < alive_.size() && alive_[index] ? make_id(index) : AGES_NULL_ID;
    }

    // Serialise into the current chunk, including the free list, so a loaded pool
    // hands out the same ids as the saved one would have.
    bool save(BlobWriter& w) const;
    // Replace the contents from the current chunk. On failure the pool is empty.
    ages_result load(BlobReader& r);

private:
    uint64_t make_id(uint32_t index) const { return (uint64_t(gen_[index]) << 32) | (index + 1u); }
    uint32_t dense_lower_bound(uint32_t index) const;

    Array<uint32_t> gen_;
    Array<uint8_t> alive_;
    Array<uint32_t> free_;   // LIFO
    Array<uint32_t> dense_;  // live slot indices, sorted
    uint32_t max_slots_ = kDefaultMaxSlots;
    uint32_t live_ = 0;
    bool ordered_ = true;
};

}  // namespace ages

#endif
