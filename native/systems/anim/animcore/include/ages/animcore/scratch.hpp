// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-worker scratch memory so RANGE entry points never allocate. Size it on
// MAIN (init, reserve); a RANGE call takes arena `worker_index`, allocates from
// it like a stack and rewinds when done with each item.
#ifndef AGES_ANIMCORE_SCRATCH_HPP
#define AGES_ANIMCORE_SCRATCH_HPP

#include <stdint.h>

#include "ages/ages_abi.h"
#include "ages/core/array.hpp"

namespace ages {
namespace anim {

class ScratchArena {
public:
    ScratchArena() = default;
    ScratchArena(uint8_t* base, uint64_t capacity) : base_(base), capacity_(capacity) {}

    // 16-byte aligned, uninitialised; null if it does not fit.
    void* alloc_bytes(uint64_t size)
    {
        const uint64_t rounded = (size + 15u) & ~uint64_t(15);
        if (rounded < size || rounded > capacity_ - used_) return nullptr;
        void* p = base_ + used_;
        used_ += rounded;
        return p;
    }
    template <class T>
    T* alloc(uint64_t count)
    {
        static_assert(alignof(T) <= 16, "alignment");
        if (count > capacity_ / sizeof(T)) return nullptr;
        return static_cast<T*>(alloc_bytes(count * sizeof(T)));
    }
    uint64_t mark() const { return used_; }
    void rewind(uint64_t mark) { used_ = mark; }
    void reset() { used_ = 0; }
    uint64_t capacity() const { return capacity_; }

private:
    uint8_t* base_ = nullptr;
    uint64_t capacity_ = 0;
    uint64_t used_ = 0;
};

class Scratch {
public:
    Scratch() = default;
    ~Scratch() { shutdown(); }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    // One arena per host worker (host->worker_count()).
    bool init(Host host);
    void shutdown();

    // MAIN. Grow every arena to at least this much. State the largest amount one
    // item needs at once; calls keep the maximum, they do not add up.
    bool reserve_bytes(uint64_t per_worker);
    // `bones` ages_transforms plus `floats` floats, with alignment slack.
    bool reserve(uint32_t bones, uint32_t floats)
    {
        return reserve_bytes(uint64_t(bones) * sizeof(ages_transform) + uint64_t(floats) * sizeof(float) + 256);
    }

    uint32_t workers() const { return workers_; }
    uint64_t bytes_per_worker() const { return per_worker_; }
    // A fresh (empty) arena for this worker; capacity 0 if the index is out of range.
    ScratchArena for_worker(uint32_t worker_index) const
    {
        if (worker_index >= workers_ || !memory_) return ScratchArena();
        return ScratchArena(memory_ + uint64_t(worker_index) * per_worker_, per_worker_);
    }

private:
    Host host_;
    uint8_t* memory_ = nullptr;
    uint64_t per_worker_ = 0;
    uint32_t workers_ = 0;
};

}  // namespace anim
}  // namespace ages

#endif
