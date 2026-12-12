// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A fixed-size bit set over cell or proxy indices. Iteration is in index order,
// which is what keeps the update deterministic.
#ifndef AGES_STREAM_BITSET_HPP
#define AGES_STREAM_BITSET_HPP

#include "ages/core/array.hpp"

namespace ages {
namespace stream {

class BitSet {
public:
    bool init(Host host, uint32_t bits)
    {
        words_.init(host, AGES_MEM_STATE);
        return words_.resize((bits + 63) / 64);
    }
    void clear()
    {
        if (!words_.empty()) memset(words_.data(), 0, size_t(words_.size()) * 8);
    }
    void set(uint32_t i) { words_[i >> 6] |= 1ull << (i & 63); }
    void reset(uint32_t i) { words_[i >> 6] &= ~(1ull << (i & 63)); }
    void assign(uint32_t i, bool v)
    {
        if (v) set(i);
        else reset(i);
    }
    bool test(uint32_t i) const { return (words_[i >> 6] >> (i & 63)) & 1; }
    // Both sets have the same size.
    void add(const BitSet& o)
    {
        for (uint32_t w = 0; w < words_.size(); ++w) words_[w] |= o.words_[w];
    }
    void copy(const BitSet& o)
    {
        if (!words_.empty()) memcpy(words_.data(), o.words_.data(), size_t(words_.size()) * 8);
    }
    // f(index) for every set bit, ascending. f may change this set only at or
    // below the index it was given.
    template <class F>
    void for_each(F f) const
    {
        for (uint32_t w = 0; w < words_.size(); ++w) {
            uint64_t bits = words_[w];
            while (bits) {
                f(w * 64 + uint32_t(__builtin_ctzll(bits)));
                bits &= bits - 1;
            }
        }
    }

private:
    Array<uint64_t> words_;
};

}  // namespace stream
}  // namespace ages

#endif
