// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::Rng: xoshiro128** 1.1 (D. Blackman and S. Vigna, public domain reference),
// seeded through splitmix64. POD: it can be stored in an Array or written to a blob.
#ifndef AGES_CORE_RNG_HPP
#define AGES_CORE_RNG_HPP

#include <stdint.h>

namespace ages {

struct Rng {
    uint32_t s[4];

    explicit Rng(uint64_t seed_value) { seed(seed_value); }
    Rng() = default;  // uninitialised: call seed()

    void seed(uint64_t seed_value)
    {
        for (int i = 0; i < 4; i += 2) {
            seed_value += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed_value;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            s[i] = uint32_t(z);
            s[i + 1] = uint32_t(z >> 32);
        }
        if (!valid()) s[0] = 1;
    }
    bool valid() const { return (s[0] | s[1] | s[2] | s[3]) != 0; }  // all zero never advances

    uint32_t next()
    {
        const uint32_t result = rotl(s[1] * 5u, 7) * 9u;
        const uint32_t t = s[1] << 9;
        s[2] ^= s[0];
        s[3] ^= s[1];
        s[1] ^= s[2];
        s[0] ^= s[3];
        s[2] ^= t;
        s[3] = rotl(s[3], 11);
        return result;
    }
    float next_float() { return float(next() >> 8) * (1.0f / 16777216.0f); }  // [0, 1)
    uint32_t next_below(uint32_t n)  // [0, n) without modulo bias; 0 if n is 0
    {
        if (n == 0) return 0;
        uint64_t m = uint64_t(next()) * n;
        if (uint32_t(m) < n) {
            const uint32_t threshold = (0u - n) % n;
            while (uint32_t(m) < threshold) m = uint64_t(next()) * n;
        }
        return uint32_t(m >> 32);
    }

private:
    static uint32_t rotl(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
};

}  // namespace ages

#endif
