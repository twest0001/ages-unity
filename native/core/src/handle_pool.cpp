// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/core/handle_pool.hpp"

namespace ages {

namespace {
constexpr uint32_t kRetired = 0xFFFFFFFFu;  // a slot whose generation is used up
}

void HandlePool::init(Host host, uint32_t max_slots, bool ordered)
{
    ordered_ = ordered;
    live_ = 0;
    gen_.init(host);
    alive_.init(host);
    free_.init(host);
    dense_.init(host);
    max_slots_ = max_slots < 0x7FFFFFFFu ? max_slots : 0x7FFFFFFFu;
}

void HandlePool::clear()
{
    gen_.clear();
    alive_.clear();
    free_.clear();
    dense_.clear();
    live_ = 0;
}

uint32_t HandlePool::dense_lower_bound(uint32_t index) const
{
    uint32_t lo = 0, hi = dense_.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (dense_[mid] < index) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint64_t HandlePool::alloc()
{
    uint32_t index;
    if (!free_.empty()) {
        index = free_.back();
        if (ordered_ && !dense_.reserve(dense_.size() + 1)) return AGES_NULL_ID;
        free_.pop();
    } else {
        index = gen_.size();
        // Reserve everything first, so a failure changes nothing and free() never
        // has to allocate.
        if (index >= max_slots_ || !gen_.reserve(index + 1) || !alive_.reserve(index + 1) ||
            !free_.reserve(index + 1) || (ordered_ && !dense_.reserve(dense_.size() + 1)))
            return AGES_NULL_ID;
        gen_.push(1u);
        alive_.push(0u);
    }
    alive_[index] = 1;
    if (ordered_) dense_.insert(dense_lower_bound(index), index);
    ++live_;
    return make_id(index);
}

bool HandlePool::valid(uint64_t id) const
{
    const uint32_t index = HandlePool::index(id);
    return id != AGES_NULL_ID && index < gen_.size() && alive_[index] && gen_[index] == generation(id);
}

bool HandlePool::free(uint64_t id)
{
    if (!valid(id)) return false;
    const uint32_t index = HandlePool::index(id);
    alive_[index] = 0;
    if (ordered_) dense_.remove_at(dense_lower_bound(index));
    --live_;
    if (++gen_[index] != kRetired) free_.push(index);
    return true;
}

bool HandlePool::save(BlobWriter& w) const
{
    const uint32_t slots = gen_.size();
    const uint32_t free_count = free_.size();
    w.put(slots);
    w.put(free_count);
    w.write(gen_.data(), uint64_t(slots) * sizeof(uint32_t));
    w.write(free_.data(), uint64_t(free_count) * sizeof(uint32_t));
    w.write(alive_.data(), slots);
    return w.ok();
}

ages_result HandlePool::load(BlobReader& r)
{
    clear();
    const auto read_all = [&]() -> ages_result {
        uint32_t slots = 0, free_count = 0;
        if (r.get(&slots) < 0 || r.get(&free_count) < 0) return AGES_ERR_CORRUPT_DATA;
        if (slots > max_slots_ || free_count > slots) return AGES_ERR_CORRUPT_DATA;
        ages_result res = r.read_array(&gen_, slots);
        if (res >= 0) res = r.read_array(&free_, free_count);
        if (res >= 0) res = r.read_array(&alive_, slots);
        if (res < 0) return res;
        if (!free_.reserve(slots) || (ordered_ && !dense_.reserve(slots))) return AGES_ERR_OUT_OF_MEMORY;

        for (uint32_t i = 0; i < free_count; ++i) {
            const uint32_t index = free_[i];
            // 2 marks "seen in the free list": rejects duplicates and live slots.
            if (index >= slots || alive_[index] != 0 || gen_[index] == kRetired) return AGES_ERR_CORRUPT_DATA;
            alive_[index] = 2;
        }
        for (uint32_t i = 0; i < slots; ++i) {
            if (gen_[i] == 0 || alive_[i] > 2) return AGES_ERR_CORRUPT_DATA;
            if (alive_[i] == 1) {
                if (gen_[i] == kRetired) return AGES_ERR_CORRUPT_DATA;
                if (ordered_) dense_.push(i);
                ++live_;
            } else if (alive_[i] == 2) {
                alive_[i] = 0;
            } else if (gen_[i] != kRetired) {
                return AGES_ERR_CORRUPT_DATA;  // a dead slot must be free or retired
            }
        }
        return AGES_OK;
    };
    const ages_result res = read_all();
    if (res < 0) clear();
    return res;
}

}  // namespace ages
